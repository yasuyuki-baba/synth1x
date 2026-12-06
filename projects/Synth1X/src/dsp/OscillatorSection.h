#pragma once
#include "Oscillator.h"
#include "ReceiverControls.h"
#include "OscillatorStack.h"
#include "SubOscillatorStack.h"
#include "OscillatorSync.h"
#include "FmPhaseCorrection.h"
#include "audio/AudioTypes.h"
#include <array>

namespace synth1x::dsp {
    class OscillatorSection {
    public:
        void prepare(const ::synth1x::audio::ProcessSpec& spec) {
            subRead.bank=nullptr;
            oversampledSlaveReady=false;
            sampleRate = spec.sampleRate;
            osc1.setSampleRate(sampleRate);
            osc2.setSampleRate(sampleRate);
        }
        void reset() { subRead.bank=nullptr; osc1.reset(); osc2.reset(); stackPhases.fill(0); subSharedPhase=0; fmPhase.reset(); oversampledSlaveReady=false; }
        void resetFmPhase() noexcept { fmPhase.reset(); }
        void resetPhase(float phase01) {
            fmPhase.reset();
            oversampledSlaveReady=false;
            osc1.resetPhase(phase01, params.osc1Wave);
            osc2.resetPhase(phase01, params.osc2Wave);
        }
        uint32_t getOsc1Phase() const noexcept { return osc1.getPhaseFixed27(); }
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

        float processSample(const Input& input)
        {
            float output;
            renderFrame<false>(&output,1,input);
            return output;
        }

        void processFrame(float* output,int factor,const Input& input)
        {
            renderFrame<true>(output,factor,input);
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
            const bool stack=stackDial>=0.5f && input.bank;
            const float f1=readFrequency(input.firstFrequency,input.firstPitch,input.pitchReceiver);
            const float f2=readFrequency(input.secondFrequency,input.secondPitch,input.pitchReceiver);
            osc1.updatePhaseIncrement(f1);
            osc2.updatePhaseIncrement(f2);
            const auto first=osc1.prepareRead(params.osc1Wave,input.pulseWidth,input.bank,input.pulseWidthBins);
            const float mix=input.mix,vol1=1.0f-mix;
            const float scale=SubOscillatorStack::normalizer(input.subGain,mix);
            if(params.osc2Wave==4)
            {
                for(int i=0;i<count;++i)
                {
                    const uint32_t master=osc1.getPhaseFixed27();
                    const float s2=osc2.readSample(4,input.pulseWidth,0,input.bank)*.65f;
                    output[i]=(first.at(master)*vol1+s2*mix)*scale;
                    osc1.advancePhase();
                    if(input.sync)osc2.synchronizeNoise(master,osc1.getPhaseFixed27());
                }
                if(input.subGain>0)
                    addFixedSub(output,count,input,f1,false,false,vol1,scale);
                subSharedPhase+=osc1.getPhaseIncFixed27()*static_cast<uint32_t>(count);
                return;
            }
            const auto second=osc2.prepareRead(params.osc2Wave,input.pulseWidth,input.bank,input.pulseWidthBins);
            const float* stackTable=nullptr;
            if(stack)
            {
                updateStackFrequencies(input.firstFrequency);
                stackTable=selectStackTable(*input.bank,f1,&first);
            }
            if(stackTable)
            {
                updateStackIncrements(input.firstPitch);
                const bool pulse=params.osc1Wave==1;
                if(pulse)
                {
                    const auto width=first.widthCoordinate();
                    renderStackLanes(output,count,osc1.getPhaseFixed27(),stackPhases,[&](uint32_t phase) {
                        return readStackPulse(stackTable,phase,width);
                    });
                }
                else renderStackLanes(output,count,osc1.getPhaseFixed27(),stackPhases,[&](uint32_t phase) {
                    return stackTable[WaveTableRead::index(phase)];
                });
                const float gain=pulse ? 0.15f : 0.3f;
                mixFixedSpan(output,count,second,mix,scale,[&](int i,uint32_t) {return output[i]*gain;});
            }
            else mixFixedSpan(output,count,second,mix,scale,[&](int,uint32_t phase) {return first.at(phase);});
            if(input.subGain>0)
                addFixedSub(output,count,input,f1,stack,stackTable!=nullptr,vol1,scale);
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
        template<class First>
        void mixFixedSpan(float* output,int count,const Oscillator::WaveRead& second,
                          float mix,float scale,First first)
        {
            const uint32_t firstStart=osc1.getPhaseFixed27(),secondStart=osc2.getPhaseFixed27();
            const uint32_t firstStep=osc1.getPhaseIncFixed27(),secondStep=osc2.getPhaseIncFixed27();
            if(mix==0.0f)
            {
                for(int i=0;i<count;++i)
                {
                    const float s1=first(i,firstStart+i*firstStep);
                    // Preserve the sign of a summed zero at waveform crossings.
                    output[i]=(s1!=0.0f ? s1 : s1+second.at(secondStart+i*secondStep)*mix)*scale;
                }
            }
            else
            {
                const float vol1=1.0f-mix;
                for(int i=0;i<count;++i)
                    output[i]=(first(i,firstStart+i*firstStep)*vol1+second.at(secondStart+i*secondStep)*mix)*scale;
            }
            osc1.setPhaseFixed27(firstStart+count*firstStep);
            osc2.setPhaseFixed27(secondStart+count*secondStep);
        }

        static float readFrequency(float base,float pitch,bool modulated)
        {
            return std::min(modulated ? ModulationEnvelope::pitchFrequency(base,pitch) : base,22000.0f);
        }

        const float* selectStackTable(const WaveTableBank& bank,float frequency,
                                      const Oscillator::WaveRead* prepared=nullptr) const
        {
            const int wave=params.osc1Wave;
            if(wave==0 || wave==1 || wave==2 || wave==5)
            {
                if(prepared)
                    return wave!=1 || prepared->pulseOffset ? prepared->table : nullptr;
                return bank.getNativeTableFor(wave==1 ? 5 : wave,frequency).first;
            }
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
                for(size_t lane=0;lane<stackPhases.size();++lane)
                {
                    const float frequency=pitch!=0
                        ? ModulationEnvelope::pitchFrequency(stackFrequencies[lane],pitch)
                        : std::min(stackFrequencies[lane],22000.0f);
                    stackIncrements[lane]=compatiblePhaseIncrement(frequency,sampleRate);
                }
                stackIncrementRate=sampleRate;
                stackIncrementPitch=pitch;
            }
        }

        static float readStackPulse(const float* table,uint32_t phase,PulseWidthRead::Coordinate width)
        {
            const auto index=WaveTableRead::index(phase);
            return width.at([&](uint32_t offset) {
                return table[index]-table[(index+offset)&WaveTableRead::indexMask];
            });
        }

        template<class Read> void renderStackLanes(float* output,int count,uint32_t main,
                                                  std::array<uint32_t,8>& phases,Read read,bool mainFirst=false) const
        {
            uint32_t phase=phases[0];
            for(int i=0;i<count;++i)
            {
                output[i]=mainFirst ? read(main)+read(phase) : read(phase)+read(main);
                phase+=stackIncrements[0];
                main+=osc1.getPhaseIncFixed27();
            }
            phases[0]=phase;
            for(size_t lane=1;lane<phases.size();++lane)
            {
                phase=phases[lane];
                for(int i=0;i<count;++i)
                {
                    output[i]+=read(phase);
                    phase+=stackIncrements[lane];
                }
                phases[lane]=phase;
            }
        }

        const float* selectSubTable(const Input& input,float f1,bool stack)
        {
            if(!input.bank || !(input.subGain>0))return nullptr;
            const bool native=!stack || (input.subShape>=0 && input.subShape<=2);
            const float hz=f1*(input.subOctave<0 ? 0.5f : 1.0f);
            return subRead.select(*input.bank,input.subShape,hz,native);
        }

        void addFixedSub(float* output,int count,const Input& input,float f1,bool stack,
                         bool lanesAdvanced,float vol1,float scale)
        {
            const auto* table=selectSubTable(input,f1,stack);
            const bool down=input.subOctave<0;
            uint32_t main=subSharedPhase;
            if(!stack)
            {
                if(!table)return;
                for(int i=0;i<count;++i)
                {
                    const auto phase=SubOscillatorStack::readPhase(main,down);
                    const float sub=WaveTableRead::linear<WaveTableRead::FractionScale::afterMultiply>(table,phase);
                    output[i]+=(sub*(vol1*scale))*input.subGain;
                    main+=osc1.getPhaseIncFixed27();
                }
                return;
            }
            if(!lanesAdvanced || !table)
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
                    return table[WaveTableRead::index(SubOscillatorStack::readPhase(phase,down))];
                },down);
                for(int i=0;i<n;++i)output[pos+i]+=((sub[i]*0.3f)*vol1*input.subGain)*scale;
                main+=osc1.getPhaseIncFixed27()*static_cast<uint32_t>(n);
                pos+=n;
            }
        }

        struct FrameReads
        {
            Oscillator::WaveRead first,second;
            const float* stack {};
            const float* sub {};
            float scale {};
            bool stackEnabled {};
        };

        FrameReads prepareFrame(const Input& input)
        {
            const float f1=readFrequency(input.firstFrequency,input.firstPitch,input.pitchReceiver);
            const float f2=readFrequency(input.secondFrequency,input.secondPitch,input.pitchReceiver);
            osc1.updatePhaseIncrement(f1);
            osc2.updatePhaseIncrement(f2);
            FrameReads reads;
            const float bins=input.pulseWidthBins>=0 ? input.pulseWidthBins : resolvePulseWidth(input.pulseWidth,0.0f);
            reads.second=osc2.prepareRead(params.osc2Wave,input.pulseWidth,input.bank,bins);
            reads.first=osc1.prepareRead(params.osc1Wave,input.pulseWidth,input.bank,bins);
            reads.scale=SubOscillatorStack::normalizer(input.subGain,input.mix);
            reads.stackEnabled=stackDial>=0.5f && input.bank;
            reads.sub=selectSubTable(input,f1,reads.stackEnabled);
            if(reads.stackEnabled)
            {
                updateStackFrequencies(input.firstFrequency);
                reads.stack=selectStackTable(*input.bank,f1);
                if(reads.stack)updateStackIncrements(input.firstPitch);
            }
            return reads;
        }

        template<bool oversampled>
        void renderFrame(float* output,int factor,const Input& input)
        {
            renderPreparedFrame<oversampled>(output,factor,input,prepareFrame(input));
        }

        template<bool oversampled>
        void renderPreparedFrame(float* output,int factor,const Input& input,const FrameReads& reads)
        {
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
            const float fmSource=scaleSecond(secondRead.at(secondStart));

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
                if(stackTable)
                {
                    fineStack=input.bank->fineTableFor(params.osc1Wave==1 ? 5 : params.osc1Wave,stackTable);
                    fineSub=input.bank->fineTableFor(input.subShape,subTable);
                }
            // FM, sync and noise advance once. Fine reads share the resolved
            // tables and follow the signed advance up to the next host boundary.
            std::array<int64_t,8> laneAdvance;
            if(stackTable)
            {
                for(size_t lane=0;lane<stackPhases.size();++lane)
                    laneAdvance[lane]=int64_t(stackIncrements[lane])+static_cast<int32_t>(phaseAdd);
            }
            const uint32_t slaveIncrement=osc2.getPhaseIncFixed27();
            int resetStep=sampleCount;
            uint32_t secondOrigin=secondStart;
            uint32_t fineSlaveEnd=0;
            if constexpr(oversampled)
            {
                // Changing the engine's oversampling factor prepares the oscillator again.
                const uint32_t masterIncrement=osc1.getPhaseIncFixed27();
                const bool useFineSync=sampleCount>1 && input.sync && params.osc2Wave!=4 && !input.ring &&
                   input.fmDepth==0 && !fmPhase.hasHistory() &&
                   fmAdvance.referenceOffset==0 && fmAdvance.referenceBefore==firstStart &&
                   masterIncrement!=0;
                if(useFineSync)
                {
                    if(oversampledSlaveReady)secondOrigin=oversampledSlavePhase;
                    oversampledSlavePhase=secondOrigin+slaveIncrement;
                    if(fmAdvance.referenceAfter<firstStart)
                    {
                        const auto distance=(kPhaseMask27+1u)-firstStart;
                        resetStep=static_cast<int>((uint64_t(distance)*sampleCount+masterIncrement-1)/masterIncrement);
                        fineSlaveEnd=static_cast<uint32_t>(uint64_t(masterIncrement-distance)*slaveIncrement/masterIncrement);
                        oversampledSlavePhase=fineSlaveEnd;
                    }
                }
                oversampledSlaveReady=useFineSync;
            }
            for(int step=0;step<sampleCount;++step)
            {
                const auto offset=[&](int64_t delta) {
                    return step==0 ? 0u : static_cast<uint32_t>(delta*step/sampleCount);
                };
                const uint32_t firstOffset=offset(firstAdvance);
                const uint32_t firstPhase=(firstStart+firstOffset)&kPhaseMask27;
                const uint32_t subPhase=subSharedPhase+firstOffset;
                float s2;
                if constexpr(oversampled)
                {
                    if(step==resetStep)secondOrigin=fineSlaveEnd-slaveIncrement;
                    const auto phase=secondOrigin+offset(slaveIncrement);
                    if(step==0)s2=secondOrigin==secondStart ? fmSource : scaleSecond(secondRead.at(phase));
                    else s2=scaleSecond(secondRead.fineAt(fineSecond,phase));
                }
                else s2=fmSource;
                float s1;
                float sub=0.0f;
                if(stackTable)
                {
                    constexpr unsigned density=WaveTableBank::fineDensity;
                    constexpr unsigned fineMask=2048*density-1;
                    const auto fineIndex=[](uint32_t phase) {
                        constexpr unsigned shift=16-WaveTableBank::fineBits;
                        return ((phase+(1u<<(shift-1)))>>shift)&fineMask;
                    };
                    const auto read=[&](uint32_t phase) {
                        if constexpr(oversampled)
                            if(step && fineStack)
                            {
                                const auto index=fineIndex(phase);
                                if(params.osc1Wave==1)
                                    return firstRead.widthCoordinate().at([&](uint32_t offset) {
                                        return fineStack[index]-fineStack[(index+offset*density)&fineMask];
                                    });
                                return fineStack[index];
                            }
                        if(params.osc1Wave==1)return readStackPulse(stackTable,phase,firstRead.widthCoordinate());
                        return stackTable[WaveTableRead::index(phase)];
                    };
                    const auto readSub=[&](uint32_t phase) {
                        phase=SubOscillatorStack::readPhase(phase,down);
                        if constexpr(oversampled)
                            if(step && fineSub)return fineSub[fineIndex(phase)];
                        return subTable[WaveTableRead::index(phase)];
                    };
                    const uint32_t lane0=stackPhases[0]+offset(laneAdvance[0]);
                    s1=read(lane0)+read(firstPhase);
                    if(subTable)sub=down ? readSub(subPhase)+readSub(lane0) : readSub(lane0)+readSub(subPhase);
                    for(size_t lane=1;lane<stackPhases.size();++lane)
                    {
                        const uint32_t phase=stackPhases[lane]+offset(laneAdvance[lane]);
                        s1+=read(phase);
                        if(subTable)sub+=readSub(phase);
                    }
                    s1*=params.osc1Wave==1 ? 0.15f : 0.3f;
                    if(!input.ring)sub*=0.3f;
                }
                else if constexpr(oversampled)
                    s1=step ? firstRead.fineAt(fineFirst,firstPhase) : firstRead.at(firstPhase);
                else s1=firstRead.at(firstPhase);
                float combined=input.ring ? ((s2*(vol2*scale))*s1+s1*(vol1*scale))
                                          : (s1*vol1+s2*vol2)*scale;
                if(input.subGain>0 && reads.stackEnabled)
                    combined+=(sub*vol1*input.subGain)*scale;
                else if(subTable)
                {
                    const auto phase=SubOscillatorStack::readPhase(subPhase,down);
                    const float value=WaveTableRead::linear<WaveTableRead::FractionScale::afterMultiply>(subTable,phase);
                    combined+=(value*(vol1*scale))*input.subGain;
                }
                output[step]=combined;
            }
            if(stackTable)
                for(size_t lane=0;lane<stackPhases.size();++lane)
                    stackPhases[lane]+=static_cast<uint32_t>(laneAdvance[lane]);

            subSharedPhase+=osc1.getPhaseIncFixed27()+phaseAdd;
            osc1.advancePhaseFixedWithOffset(phaseAdd);
            if (params.osc2Wave == 4) {
                if(input.sync)osc2.synchronizeNoise(fmAdvance.referenceBefore,fmAdvance.referenceAfter);
            } else if (input.sync) {
                const auto next=OscillatorSync::advance(fmAdvance.referenceBefore,osc2.getPhaseFixed27(),
                    osc1.getPhaseIncFixed27(),osc2.getPhaseIncFixed27(),fmAdvance.referenceOffset);
                osc2.setPhaseFixed27(next.second);
            } else {
                osc2.advancePhase();
            }
        }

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
        FmPhaseCorrection fmPhase;
    private:
        uint32_t oversampledSlavePhase {};
        bool oversampledSlaveReady {};
        std::array<uint32_t,8> stackIncrements {};
        float stackIncrementRate {},stackIncrementPitch {};
        struct SubTableRead
        {
            const WaveTableBank* bank {};
            uint64_t revision {};
            float frequency {};
            int shape {};
            bool native {};
            const float* table {};

            const float* select(const WaveTableBank& source,int newShape,float hz,bool useNative)
            {
                if(bank!=&source || revision!=source.tableRevision() || shape!=newShape
                    || frequency!=hz || native!=useNative)
                {
                    table=useNative ? source.getNativeTableFor(newShape,hz).first
                                    : source.getTableFor(newShape,hz).first;
                    bank=&source;revision=source.tableRevision();shape=newShape;
                    frequency=hz;native=useNative;
                }
                return table;
            }
        } subRead;
        float pulseWidthSource{},pulseWidthControl{},pulseWidthBins{};
        bool pulseWidthReady{};
    };
}
