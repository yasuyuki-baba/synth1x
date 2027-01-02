#pragma once
#include "Oscillator.h"
#include "ReceiverControls.h"
#include "OscillatorStack.h"
#include "OversamplingSettings.h"
#include "SubOscillator.h"
#include "StereoFloat.h"
#include "OscillatorSync.h"
#include "FmPhaseCorrection.h"
#include "audio/AudioTypes.h"
#include <array>
#include <bit>

namespace synth1x::dsp {
    class OscillatorSection {
    public:
        struct Settings {
            int osc1Wave{0}, osc2Wave{0};
        } params;

        uint32_t subSharedPhase {0};
        float stackDial {0}, cachedStackDial {-1};
        float stackBase {-1.0f};
        std::array<float,8> stackFrequencies {};
        std::array<uint32_t,8> stackPhases {};
        float sampleRate{44100.0f};
        Oscillator osc1, osc2;

        struct Input
        {
            float firstFrequency {},secondFrequency {};
            float pulseWidth {0.5f},mix {},fmDepth {};
            bool sync {},ring {};
            float subGain {};
            int subShape {},subOctave {-1};
            const WaveTableBank* bank {};
            float pulseWidthBins {-1},firstPitch {},secondPitch {};
            bool pitchReceiver {},correctFmPhase {},fmTargetActive {};
        };

        void prepare(const ::synth1x::audio::ProcessSpec& spec) {
            subRead={};
            oversampledSlave.reset();
            sampleRate = spec.sampleRate;
            osc1.setSampleRate(sampleRate);
            osc2.setSampleRate(sampleRate);
        }
        void reset()
        {
            subRead={};
            osc1.reset();
            osc2.reset();
            stackPhases.fill(0);
            subSharedPhase=0;
            resetFmPhase();
            oversampledSlave.reset();
        }
        void resetFmPhase() noexcept {
            fmPhase.reset();
            fineFmOffset=0;
            oversampledSlave.resetFm();
        }
        void resetFineFm() noexcept { fineFmOffset=0; }
        void resetPhase(float phase01) {
            resetFmPhase();
            oversampledSlave.reset();
            osc1.resetPhase(phase01);
            osc2.resetPhase(phase01);
        }
        uint32_t getOsc1Phase() const noexcept { return osc1.getPhaseFixed27(); }
        uint32_t getSyncPhase() const noexcept { return fmPhase.referencePhase(getOsc1Phase()); }
        std::array<uint32_t,4> readPhaseWords() const noexcept {
            return {{osc1.getPhaseFixed27(),osc2.getPhaseFixed27(),
                     osc1.getPhaseIncFixed27(),osc2.getPhaseIncFixed27()}};
        }

        float resolvePulseWidth(float width,float control) noexcept
        {
            // Only value conversion is cached. Phase, receivers and random state
            // still advance on their original sample/segment boundaries.
            if(!pulseWidthReady || width!=pulseWidthSource || control!=pulseWidthControl)
            {
                pulseWidthBins=ModulationEnvelope::pulseWidthForDial(fractionalDial(width),control);
                pulseWidthSource=width;pulseWidthControl=control;pulseWidthReady=true;
            }
            return pulseWidthBins;
        }

        float processSample(const Input& input)
        {
            float output;
            renderPreparedFrame<false>(&output,1,input,prepareFrame(input));
            return output;
        }

        void processFrame(float* output,int factor,const Input& input)
        {
            const auto reads=prepareFrame(input);
            if(factor>1 && usesFineFm(input))
                renderPreparedFrame<true,true>(output,factor,input,reads);
            else
                renderPreparedFrame<true>(output,factor,input,reads);
        }

        void processAttackFrame(float* output,int factor,const Input& input,
            const PulseWidthRead::Coordinate* widths,double pitchSlope,double depthSlope)
        {
            const auto reads=prepareFrame(input);
            if(usesFineFm(input))
                renderPreparedFrame<true,true,Ramp::attack>(output,factor,input,reads,widths,pitchSlope,depthSlope);
            else
                renderPreparedFrame<true,false,Ramp::attack>(output,factor,input,reads,widths,pitchSlope,depthSlope);
        }

        void processPulseRamp(float* output,int factor,const Input& input,const PulseWidthRead::Coordinate* widths)
        {
            const auto reads=prepareFrame(input);
            // The FM drive is the original OSC2 sequence. Its depth can be zero.
            if(usesFineFm(input))
                renderPreparedFrame<true,true,Ramp::pulse>(output,factor,input,reads,widths);
            else
                renderPreparedFrame<true,false,Ramp::pulse>(output,factor,input,reads,widths);
        }

        // The caller supplies constant frequencies and width, with zero FM
        // and no ring. Only the noise slave handles sync in this path.
        bool supportsFixedSpan(const WaveTableBank* bank,bool sync=false) const noexcept
        {
            const bool stack=stackDial>=0.5f && bank;
            return !fmPhase.hasHistory() && params.osc1Wave!=4 && (!sync || params.osc2Wave==4) &&
                   (!stack || params.osc2Wave!=4) &&
                   (!stack || (params.osc1Wave>=0 && params.osc1Wave<=3));
        }

        enum class RenderPath { frame, independentRun, coupledRun };

        RenderPath selectRenderPath(const WaveTableBank* bank,bool sync,bool ring,bool hasFm) const noexcept
        {
            if(!ring && !hasFm && supportsFixedSpan(bank,sync))
                return RenderPath::independentRun;
            if(params.osc1Wave==4 || params.osc2Wave==4)
                return RenderPath::frame;
            return RenderPath::coupledRun;
        }

        void renderFixedSpan(float* output,int count,const Input& input)
        {
            const bool noise=params.osc2Wave==4;
            const auto reads=prepareFrame(input,noise);
            const float mix=input.mix,vol1=1.0f-mix,scale=reads.scale;
            const auto firstPhase=osc1.phaseRun();
            const auto secondPhase=osc2.phaseRun();
            const auto firstAt=[&](int i) {return reads.first.at(firstPhase(i));};
            const auto secondAt=[&](int i) {return reads.second.at(secondPhase(i));};
            // Only OSC2 zero crossings need the muted Stack sum. Advance all lanes once per span.
            if(reads.stack && mix==1.f && !noise)
            {
                const auto stackAt=[&](int i) {
                    std::array<uint32_t,8> lanes;
                    for(size_t lane=0;lane<lanes.size();++lane)
                        lanes[lane]=stackPhases[lane]+stackIncrements[lane]*i;
                    return readStack<false>(reads,0,nullptr,nullptr,firstPhase(i),
                        subSharedPhase+osc1.getPhaseIncFixed27()*i,input.subOctave<0,lanes,reads.first.widthCoordinate()).main;
                };
                mixFixedSpan(output,count,mix,scale,stackAt,secondAt);
                for(size_t lane=0;lane<stackPhases.size();++lane)
                    stackPhases[lane]+=stackIncrements[lane]*count;
            }
            else if(noise)
            {
                // Noise clocks even when muted and has no slave phase advance.
                for(int i=0;i<count;++i)
                {
                    const float s2=osc2.readSample(4,input.pulseWidth,0,input.bank)*.65f;
                    output[i]=(firstAt(i)*vol1+s2*mix)*scale;
                    if(input.sync)osc2.synchronizeNoise(firstPhase(i),firstPhase(i+1));
                }
            }
            else if(const float* stackTable=reads.stack)
            {
                const auto width=reads.first.widthCoordinate();
                // Select the pulse reader once per span, outside the lane loop.
                if(!width.low)
                    renderStackLanes(output,count,osc1.getPhaseFixed27(),stackPhases,[&](uint32_t phase) {
                        return OscillatorStack::read(stackTable,phase);
                    });
                else
                    renderStackLanes<true>(output,count,osc1.getPhaseFixed27(),stackPhases,[&](uint32_t phase) {
                        return OscillatorStack::readPulse(stackTable,phase,width);
                    });
                const float gain=params.osc1Wave==1 ? 0.15f : 0.3f;
                const auto stackAt=[&](int i) {return output[i]*gain;};
                mixFixedSpan(output,count,mix,scale,stackAt,secondAt);
            }
#if SYNTH1X_STEREO_UNFUSED
            // Inlining both linear reads can change which mix product is fused on FMA targets.
            else if(reads.first.table && reads.second.table && !reads.first.pulseOffset && !reads.second.pulseOffset)
                mixFixedSpan(output,count,mix,scale,
                    [&](int i){return WaveTableRead::linear(reads.first.table,firstPhase(i));},
                    [&](int i){return WaveTableRead::linear(reads.second.table,secondPhase(i));});
#endif
            else mixFixedSpan(output,count,mix,scale,firstAt,secondAt);
            osc1.setPhaseFixed27(firstPhase(count));
            if(!noise)osc2.setPhaseFixed27(secondPhase(count));
            if(input.subGain>0)
                addFixedSub(output,count,input,reads,vol1,scale);
            subSharedPhase+=osc1.getPhaseIncFixed27()*static_cast<uint32_t>(count);
        }

        // Tonal reads depend on pitch and width. Coupling still uses each
        // sample's modulator, FM carry and master wrap before advancing phases.
        void renderCoupledRun(float* output,int count,Input input,const FmControl* fm)
        {
            const auto reads=prepareFrame(input);
            for(int i=0;i<count;++i)
            {
                input.fmDepth=fm[i].depth;
                input.fmTargetActive=fm[i].targetActive;
                renderPreparedFrame<false>(output+i,1,input,reads);
            }
        }

    private:
        template<class First,class Second>
        static void mixFixedSpan(float* output,int count,float mix,float scale,First firstAt,Second secondAt)
        {
            // At a zero crossing the muted signal still determines the sign of zero.
            const auto solo=[&](auto audible,auto muted,float gain) {
                for(int i=0;i<count;++i)
                {
                    const float value=audible(i);
                    output[i]=(value!=0.0f ? value : value+muted(i)*gain)*scale;
                }
            };
            if(mix==0.0f)solo(firstAt,secondAt,mix);
            else if(mix==1.0f)solo(secondAt,firstAt,0.0f);
            else
            {
                const float vol1=1.0f-mix;
                for(int i=0;i<count;++i)
                    output[i]=(firstAt(i)*vol1+secondAt(i)*mix)*scale;
            }
        }

        static float resolveFrequencyHz(float base,float pitch,bool modulated)
        {
            return std::min(modulated ? ModulationEnvelope::pitchFrequency(base,pitch) : base,22000.0f);
        }

        const float* selectStackTable(const WaveTableBank& bank,float frequency,
                                      const Oscillator::WaveRead& first) const
        {
            const int wave=params.osc1Wave;
            if(wave==0 || wave==2)return first.table;
            if(wave==1)return first.pulseOffset ? first.table : nullptr;
            if(wave==5)return bank.getNativeTableFor(5,frequency).first;
            // Sine Stack selects by requested frequency. The ordinary sine
            // reader uses the frequency reconstructed from its phase increment.
            return bank.getTableFor(wave,frequency).first;
        }

        void updateStackFrequencies(float base)
        {
            if(stackBase != base || cachedStackDial != stackDial)
            {
                stackFrequencies=OscillatorStack::frequencies(base,stackDial);
                stackIncrementRate=0;
                stackBase=base;cachedStackDial=stackDial;
            }
        }

        void updateStackIncrements(float pitch)
        {
            if(stackIncrementRate!=sampleRate || stackIncrementPitch!=pitch)
            {
                const ModulationEnvelope::Pitch curve(pitch);
                for(size_t lane=0;lane<stackPhases.size();++lane)
                {
                    const float frequency=curve.frequency(stackFrequencies[lane]);
                    stackIncrements[lane]=compatiblePhaseIncrement(frequency,sampleRate);
                }
                stackIncrementRate=sampleRate;
                stackIncrementPitch=pitch;
            }
        }

        // Pulse reads several bins per lane. A separate phase loop keeps those updates vectorizable.
        // For single-bin reads, advance each lane as soon as its sample has been summed.
        template<bool pulse=false,class Read>
        void renderStackLanes(float* output,int count,uint32_t main,std::array<uint32_t,8>& phases,
                              Read read,bool mainFirst=false) const
        {
            auto current=phases;
            const auto step=osc1.getPhaseIncFixed27();
            for(int i=0;i<count;++i)
            {
                float sum=mainFirst ? read(main)+read(current[0]) : read(current[0])+read(main);
                if constexpr(!pulse)current[0]+=stackIncrements[0];
                for(size_t lane=1;lane<current.size();++lane)
                {
                    sum+=read(current[lane]);
                    if constexpr(!pulse)current[lane]+=stackIncrements[lane];
                }
                output[i]=sum;
                if constexpr(pulse)
                    for(size_t lane=0;lane<current.size();++lane)current[lane]+=stackIncrements[lane];
                main+=step;
            }
            phases=current;
        }

        const float* selectSubTable(const Input& input,float f1,bool stack)
        {
            if(!input.bank || !(input.subGain>0))return nullptr;
            const bool native=!stack || (input.subShape>=0 && input.subShape<=2);
            const float hz=f1*(input.subOctave<0 ? 0.5f : 1.0f);
            return subRead.select(*input.bank,input.subShape,hz,native);
        }

        struct FrameReads
        {
            Oscillator::WaveRead first,second;
            const float* stack {};
            const float* sub {};
            float scale {};
            bool stackEnabled {};
        };

        void addFixedSub(float* output,int count,const Input& input,const FrameReads& reads,
                         float vol1,float scale)
        {
            const auto* table=reads.sub;
            const bool down=input.subOctave<0;
            uint32_t main=subSharedPhase;
            if(!reads.stackEnabled)
            {
                if(!table)return;
                for(int i=0;i<count;++i)
                {
                    const auto phase=SubOscillator::readPhase(main,down);
                    const float sub=WaveTableRead::linear<WaveTableRead::FractionScale::afterMultiply>(table,phase);
                    output[i]+=(sub*(vol1*scale))*input.subGain;
                    main+=osc1.getPhaseIncFixed27();
                }
                return;
            }
            if(!reads.stack || !table)
            {
                for(int i=0;i<count;++i)output[i]+=(0.0f*vol1*input.subGain)*scale;
                return;
            }
            // Replay the unsigned lane increments from their starting words.
            // Only the primary render commits lane state.
            auto phases=stackPhases;
            for(size_t lane=0;lane<phases.size();++lane)
                phases[lane]-=stackIncrements[lane]*static_cast<uint32_t>(count);
            std::array<float,64> sub;
            for(int pos=0;pos<count;)
            {
                const int n=std::min(count-pos,static_cast<int>(sub.size()));
                renderStackLanes(sub.data(),n,main,phases,[&](uint32_t phase) {
                    return OscillatorStack::read(table,SubOscillator::readPhase(phase,down));
                },down);
                for(int i=0;i<n;++i)output[pos+i]+=((sub[i]*0.3f)*vol1*input.subGain)*scale;
                main+=osc1.getPhaseIncFixed27()*static_cast<uint32_t>(n);
                pos+=n;
            }
        }

        bool usesFineFm(const Input& input) const noexcept
        {
            return fineFmOffset || (input.fmDepth!=0.f && !input.ring && params.osc2Wave!=4);
        }

        FrameReads prepareFrame(const Input& input,bool deferNoiseRead=false)
        {
            const float f1=resolveFrequencyHz(input.firstFrequency,input.firstPitch,input.pitchReceiver);
            const float f2=resolveFrequencyHz(input.secondFrequency,input.secondPitch,input.pitchReceiver);
            osc1.updatePhaseIncrement(f1);
            osc2.updatePhaseIncrement(f2);
            FrameReads reads;
            const float bins=input.pulseWidthBins>=0 ? input.pulseWidthBins : resolvePulseWidth(input.pulseWidth,0.0f);
            // A fixed span clocks the noise generator once per output sample.
            if(!deferNoiseRead)reads.second=osc2.prepareRead(params.osc2Wave,input.pulseWidth,input.bank,bins);
            reads.first=osc1.prepareRead(params.osc1Wave,input.pulseWidth,input.bank,bins);
            reads.scale=SubOscillator::normalizer(input.subGain,input.mix);
            reads.stackEnabled=stackDial>=0.5f && input.bank;
            reads.sub=selectSubTable(input,f1,reads.stackEnabled);
            if(reads.stackEnabled)
            {
                updateStackFrequencies(input.firstFrequency);
                reads.stack=selectStackTable(*input.bank,f1,reads.first);
                if(reads.stack)updateStackIncrements(input.firstPitch);
            }
            return reads;
        }

        OscillatorSync::SlaveFrame prepareSlaveFrame(const Input& input,int count,
                                                     const FmPhaseCorrection::Advance& fm)
        {
            const bool tonalSync=count>1 && input.sync && params.osc2Wave!=4;
            if(tonalSync && !input.ring && input.fmDepth!=0)
                return oversampledSlave.prepareFm(count,fm.referenceBefore,fm.referenceAfter,
                    osc1.getPhaseIncFixed27(),static_cast<int32_t>(fm.referenceOffset),input.fmDepth,
                    osc2.getPhaseFixed27(),osc2.getPhaseIncFixed27());

            const auto start=osc1.getPhaseFixed27();
            // Ring bypasses FM even with a nonzero dial. A phase offset from
            // earlier FM can still separate the audible and native clocks.
            const bool fineSync=tonalSync && (!input.ring || fineFmOffset==0) &&
                !fmPhase.hasHistory() && fm.referenceOffset==0 && fm.referenceBefore==start;
            return oversampledSlave.prepare(fineSync,count,start,fm.referenceAfter,
                osc1.getPhaseIncFixed27(),osc2.getPhaseFixed27(),osc2.getPhaseIncFixed27());
        }

        struct StackSample { float main,sub; };

        template<bool oversampled>
        StackSample readStack(const FrameReads& reads,int step,const float* fineStack,const float* fineSub,
                              uint32_t firstPhase,uint32_t subPhase,bool down,const std::array<uint32_t,8>& phases,
                              PulseWidthRead::Coordinate width) const
        {
            // The lower Sub octave adds the root first. Keep the lane order for both sums.
            const auto sum=[&](auto read,uint32_t root,bool rootFirst) {
                const uint32_t lane0=phases[0];
                float value=rootFirst ? read(root)+read(lane0) : read(lane0)+read(root);
                for(size_t lane=1;lane<phases.size();++lane)value+=read(phases[lane]);
                return value;
            };
            // Decide once for the root and all eight lanes. Sub always uses direct reads.
            const auto mainSum=[&]<unsigned bits>(const float* table) {
                if(!width.low)
                    return sum([&](uint32_t p){return OscillatorStack::read<bits>(table,p);},firstPhase,false);
                return sum([&](uint32_t p){return OscillatorStack::readPulse<bits>(table,p,width);},firstPhase,false);
            };
            float main=oversampled && step && fineStack
                ? mainSum.template operator()<WaveTableBank::fineBits>(fineStack)
                : mainSum.template operator()<0>(reads.stack);
            float sub=0.f;
            if(reads.sub)
            {
                const auto subAt=[&](uint32_t phase){return SubOscillator::readPhase(phase,down);};
                if(oversampled && step && fineSub)
                    sub=sum([&](uint32_t phase){return OscillatorStack::read<WaveTableBank::fineBits>(fineSub,subAt(phase));},subPhase,down);
                else
                    sub=sum([&](uint32_t phase){return OscillatorStack::read(reads.sub,subAt(phase));},subPhase,down);
            }
            main*=params.osc1Wave==1 ? 0.15f : 0.3f;
            return {main,sub};
        }

        void advanceFrame(bool sync,const FmPhaseCorrection::Advance& fm)
        {
            subSharedPhase+=osc1.getPhaseIncFixed27()+fm.audibleOffset;
            osc1.advancePhase(fm.audibleOffset);
            if(params.osc2Wave==4)
            {
                if(sync)osc2.synchronizeNoise(fm.referenceBefore,fm.referenceAfter);
            }
            else if(sync)
            {
                const auto next=OscillatorSync::advance(fm.referenceBefore,osc2.getPhaseFixed27(),
                    osc1.getPhaseIncFixed27(),osc2.getPhaseIncFixed27(),fm.referenceOffset);
                osc2.setPhaseFixed27(next.second);
            }
            else osc2.advancePhase();
        }

        enum class Ramp { none, pulse, attack };

        template<bool oversampled,bool fineFm=false,Ramp mode=Ramp::none>
        void renderPreparedFrame(float* output,int factor,const Input& input,const FrameReads& reads,const PulseWidthRead::Coordinate* widths=nullptr,
                                double pitchSlope=0.,double depthSlope=0.)
        {
            constexpr bool attack=mode==Ramp::attack;
            constexpr bool ramp=mode!=Ramp::none;
            const bool movePulse=mode==Ramp::pulse || (attack && widths);
            const int sampleCount=oversampled ? factor : 1;
            const uint32_t firstStart=osc1.getPhaseFixed27();
            const auto& secondRead=reads.second;
            const bool ringUsesFmGain=input.ring && (input.fmDepth!=0 || input.fmTargetActive);
            const float* fineFirst=nullptr;
            const float* fineSecond=nullptr;
            if constexpr(oversampled)
            {
                if(!reads.stack)fineFirst=reads.first.fineTable(input.bank,params.osc1Wave);
                fineSecond=secondRead.fineTable(input.bank,params.osc2Wave);
            }

            const auto scaleSecond=[&](float value) {
                if(params.osc2Wave==4 && !ringUsesFmGain)value*=.65f;
                if(params.osc2Wave==1 && ringUsesFmGain)value*=2.0f;
                return value;
            };
            const uint32_t secondStart=osc2.getPhaseFixed27();
            const auto needsWidthRead=[&](const auto& read) {
                return read.pulseOffset && (movePulse || (sampleCount>1 && read.pulseFraction!=0.f));
            };
            const auto widthAt=[&](const auto& read,int step) {
                return movePulse ? widths[step] : read.widthCoordinate();
            };
            const bool moveSecond=needsWidthRead(secondRead) && input.mix!=0.f;
            // The audible pulse can use a finer width grid than the FM drive.
            // Without FM nothing else consumes it.
            const float fmSource=moveSecond && !fineFm ? 0.f : scaleSecond(secondRead.at(secondStart));

            // Native isolated two-tone/noise captures use a linear crossfade.
            const float vol1 = 1.0f - input.mix;
            const float vol2 = input.mix;
            const float scale = reads.scale;

            // Native Windows kernels use MULSS then CVTTSS2SI, not nearest rounding.
            // VCO dispatch tests Ring (+0x168) before its FM branch. The
            // audited ring kernel advances both phases without an FM offset.
            const auto fmAdvance=fmPhase.advance(input.ring ? 0.0f : input.fmDepth,fmSource,
                osc1.getPhaseIncFixed27(),firstStart,input.correctFmPhase && !input.ring);
            const uint32_t phaseAdd=fmAdvance.audibleOffset;
            const int64_t firstAdvance=int64_t(osc1.getPhaseIncFixed27())+static_cast<int32_t>(phaseAdd);

            const auto& firstRead=reads.first;
            const bool down=input.subOctave<0;
            const float* stackTable=reads.stack;
            const float* subTable=reads.sub;
            const float* fineStack=nullptr;
            const float* fineSub=nullptr;
            if constexpr(oversampled)
            {
                if(stackTable)
                    fineStack=input.bank->fineTableFor(params.osc1Wave==1 ? 5 : params.osc1Wave,stackTable);
                if(subTable)
                    fineSub=input.bank->fineTableFor(input.subShape,subTable);
            }

            // Stack reads need 27 phase bits plus one for the lower Sub octave.
            // Four spare bits hold fractional steps through 16x. Bias a lane
            // once when FM reverses it so the shift truncates toward zero.
            static_assert(OversamplingSettings::factors.back()<=16);
            const int shift=std::countr_zero(static_cast<unsigned>(sampleCount));
            std::array<uint32_t,8> laneAdvance,scaledPhases;
            if(oversampled && stackTable)
            {
                const uint32_t backwardFm=static_cast<int32_t>(phaseAdd)<0 ? 0u-phaseAdd : 0u;
                for(size_t lane=0;lane<stackPhases.size();++lane)
                {
                    const uint32_t bias=stackIncrements[lane]<backwardFm ? sampleCount-1 : 0;
                    laneAdvance[lane]=stackIncrements[lane]+phaseAdd;
                    scaledPhases[lane]=(stackPhases[lane]<<shift)+bias;
                }
            }
            const uint32_t slaveIncrement=osc2.getPhaseIncFixed27();
            OscillatorSync::SlaveFrame slaveFrame{};
            if constexpr(oversampled)
                slaveFrame=prepareSlaveFrame(input,sampleCount,fmAdvance);

            // The audible pulse and the original FM drive share a saw read
            // at the same phase. Keep both only when both signals are needed.
            std::array<float,OversamplingSettings::factors.back()> native;
            float* const drive=fineFm && (ramp || moveSecond) ? native.data() : output;
            std::array<double,OversamplingSettings::factors.back()> attackDelta;
            const auto readSecond=[&](int step) {
                if constexpr(!oversampled)return fmSource;
                auto phase=slaveFrame.phaseAt(step,(slaveIncrement*step)>>shift);
                if constexpr(attack)
                {
                    const double t=double(step)/sampleCount;
                    // Integral of a linear frequency ramp about its mean. Respect sync resets.
                    if(slaveFrame.resetStep==sampleCount)
                        phase+=static_cast<int32_t>(0.5*pitchSlope*t*(t-1.));
                }
                if(moveSecond)
                {
                    const auto width=widthAt(secondRead,step);
                    const float pulse=secondRead.pulseAt(step ? fineSecond : nullptr,phase,width,
                                                        fineFm ? drive+step : nullptr);
                    if constexpr(fineFm)drive[step]=scaleSecond(drive[step]);
                    return scaleSecond(pulse);
                }
                if(step==0)return phase==secondStart ? fmSource : scaleSecond(secondRead.at(phase));
                return scaleSecond(secondRead.fineAt(fineSecond,phase));
            };

            // Sync rejoins the native reset clock at each frame boundary.
            double center=fmSource;
            if constexpr(fineFm || ramp)
            {
                double sum=0.,change=0.;
                for(int step=0;step<sampleCount;++step)
                {
                    output[step]=readSecond(step);
                    if constexpr(fineFm)
                    {
                        if(ramp && !moveSecond)drive[step]=output[step];
                        if constexpr(attack)
                        {
                            const double t=(step+0.5)/sampleCount;
                            attackDelta[step]=drive[step]*depthSlope*(t-0.5);
                            if(pitchSlope!=0. && step!=0 && !input.ring && input.fmDepth!=0.f)
                            {
                                // Keep the old FM drive integral, even for a modulated pulse.
                                const auto heldPhase=slaveFrame.phaseAt(step,(slaveIncrement*step)>>shift);
                                const float held=scaleSecond(secondRead.fineAt(fineSecond,heldPhase));
                                attackDelta[step]+=input.fmDepth*(double(drive[step])-held);
                                drive[step]=held;
                            }
                            change+=attackDelta[step];
                        }
                        sum+=drive[step];
                    }
                }
                if(fineFm && input.sync)center=sum/sampleCount;
                if constexpr(attack && fineFm)
                {
                    // Center the extra modulation so the next frame inherits
                    // exactly the same FM phase as the held control.
                    const double mean=change/sampleCount;
                    for(int i=0;i<sampleCount;++i)attackDelta[i]=(attackDelta[i]-mean)/sampleCount;
                }
            }
            // Unsigned fixed-point wraps preserve the extra octave bit of Sub.
            constexpr int fractionBits=24;
            const double fineDepth=fineFm && !input.ring && params.osc2Wave!=4
                ? double(input.fmDepth)*(1u<<(fractionBits-shift)) : 0.;
            uint64_t correction=fineFm ? fineFmOffset : 0;
            double attackOffset=0.;
            for(int step=0;step<sampleCount;++step)
            {
                const auto offset=[&](int64_t delta) {
                    const auto product=delta*step;
                    return static_cast<uint32_t>((product+(product<0 ? sampleCount-1 : 0))>>shift);
                };
                uint32_t fmOffset=static_cast<uint32_t>(correction>>fractionBits);
                if constexpr(attack && fineFm)
                {
                    fmOffset+=static_cast<int32_t>(attackOffset);
                    attackOffset+=attackDelta[step];
                }
                const uint32_t firstOffset=offset(firstAdvance)+fmOffset;
                const uint32_t firstPhase=(firstStart+firstOffset)&kPhaseMask27;
                const uint32_t subPhase=subSharedPhase+firstOffset;

                const float second=fineFm || ramp ? output[step] : readSecond(step);
                if constexpr(fineFm)
                    correction+=static_cast<int64_t>((double(drive[step])-center)*fineDepth);

                float first;
                float sub=0.0f;
                if(stackTable)
                {
                    std::array<uint32_t,8> substepPhases;
                    if constexpr(oversampled)
                    {
                        // Keep phase updates together for SIMD, including muted steps.
                        for(size_t lane=0;lane<substepPhases.size();++lane)
                        {
                            substepPhases[lane]=(scaledPhases[lane]>>shift)+fmOffset;
                            scaledPhases[lane]+=laneAdvance[lane];
                        }
                    }
                    // At a zero crossing OSC1 can still affect the sign of zero.
                    if(!input.ring && vol1==0.f && second!=0.f)first=0.f;
                    else
                    {
                        const auto width=movePulse && firstRead.pulseOffset ? widths[step] : firstRead.widthCoordinate();
                        const auto& phases=oversampled ? substepPhases : stackPhases;
                        const auto stack=readStack<oversampled>(reads,step,fineStack,fineSub,
                            firstPhase,subPhase,down,phases,width);
                        first=stack.main;
                        sub=input.ring ? stack.sub : stack.sub*0.3f;
                    }
                }
                else if constexpr(oversampled)
                    first=needsWidthRead(firstRead)
                        ? firstRead.pulseAt(step ? fineFirst : nullptr,firstPhase,widthAt(firstRead,step))
                        : step ? firstRead.fineAt(fineFirst,firstPhase) : firstRead.at(firstPhase);
                else first=firstRead.at(firstPhase);

                float combined=input.ring ? ((second*(vol2*scale))*first+first*(vol1*scale))
                                          : (first*vol1+second*vol2)*scale;
                if(input.subGain>0 && reads.stackEnabled)
                    combined+=(sub*vol1*input.subGain)*scale;
                else if(subTable)
                {
                    const auto phase=SubOscillator::readPhase(subPhase,down);
                    constexpr auto scaleOrder=WaveTableRead::FractionScale::afterMultiply;
                    const float value=oversampled && step && fineSub
                        ? WaveTableRead::linear<scaleOrder,WaveTableBank::fineBits>(fineSub,phase)
                        : WaveTableRead::linear<scaleOrder>(subTable,phase);
                    combined+=(value*(vol1*scale))*input.subGain;
                }
                output[step]=combined;
            }

            // Commit phase state once, after all intermediate samples.
            if constexpr(fineFm)
                if(!input.sync)fineFmOffset=correction;
            if(stackTable)
                for(size_t lane=0;lane<stackPhases.size();++lane)
                    stackPhases[lane]+=stackIncrements[lane]+phaseAdd;

            advanceFrame(input.sync,fmAdvance);
        }

        FmPhaseCorrection fmPhase;
        uint64_t fineFmOffset{};
        OscillatorSync::OversampledSlave oversampledSlave;
        std::array<uint32_t,8> stackIncrements {};
        float stackIncrementRate {},stackIncrementPitch {};
        SubOscillator::TableCache subRead;
        float pulseWidthSource{},pulseWidthControl{},pulseWidthBins{};
        bool pulseWidthReady{};
    };
}
