#pragma once

#include "StereoFloat.h"
#include <algorithm>
#include <array>
#include <memory>
#include <cmath>
#include <cstdint>
#include "FractionalDial.h"
#include "ControlTables.h"
#include "ModulationStep.h"

namespace synth1x::dsp
{
    // Win64 CChorus x1/x2/x4 recurrence used by EffectPair. Fractional dials
    // interpolate compatible control knots. All settings share real tap coordinates;
    // integer knots preserve control mapping, oscillator recurrence and tail timing.
    class ChorusKernel
    {
    public:
        static float timeSeconds(int dial) noexcept
        {return chorusTimeWords[static_cast<size_t>(std::clamp(dial,0,127))];}
        static float depthRatio(int dial) noexcept
        {return chorusDepthWords[static_cast<size_t>(std::clamp(dial,0,127))];}
        static float rateHz(int dial) noexcept
        {return chorusRateWords[static_cast<size_t>(std::clamp(dial,0,127))];}
        static float timeSeconds(float dial) noexcept
        {return interpolateDial(dial,[](int value){return timeSeconds(value);});}
        static float depthRatio(float dial) noexcept
        {return interpolateDial(dial,[](int value){return depthRatio(value);});}
        static float rateHz(float dial) noexcept
        {return interpolateDial(dial,[](int value){return rateHz(value);});}
        bool configure(int rate,int voices,int time,int depth,int speed,int feedback,int level) noexcept
        {
            if(rate<=0 || (voices!=1 && voices!=2 && voices!=4))return false;
            sampleRate=rate;type=voices;depthDial=depth;timeDial=time;rateDial=speed;
            delayFrames=static_cast<int>(timeSeconds(time)*static_cast<float>(rate));
            depthFrames=static_cast<int>(static_cast<float>(delayFrames)*depthRatio(depth));
            period=static_cast<int>(static_cast<float>(rate)/rateHz(speed));
            coefficient=modulationStep(rateHz(speed),static_cast<float>(rate));
            delayExtent=static_cast<float>(delayFrames);
            depthExtent=static_cast<float>(depthFrames);
            periodExtent=static_cast<float>(period);
            updateScale();
            updatePhaseExtent();
            setFeedbackDial(feedback);
            wet=static_cast<float>(level)*(1.0f/127.0f);
            write=static_cast<int>((read+delayFrames)&mask);
            return true;
        }
        void reset() noexcept
        {
            clearHistory();
            read=0;write=delayFrames&mask;phaseSin=0;phaseCos=initialCosine;silentFrames=tailFrames+1;
        }
        void setTimeDial(float dial) noexcept
        {
            timeDial=std::clamp(dial,0.0f,127.0f);
            delayExtent=interpolateDial(timeDial,[&](int value){return static_cast<int>(timeSeconds(value)*static_cast<float>(sampleRate));});
            delayFrames=static_cast<int>(delayExtent);
            setDepthDial(depthDial);
            // The two FIRs follow the input timeline, even during Time automation.
            if(oversampling)read=(write-delayFrames)&mask;
            else write=(read+delayFrames)&mask;
            setFeedbackDial(feedbackDial);
        }
        void setDepthDial(float dial) noexcept
        {
            depthDial=std::clamp(dial,0.0f,127.0f);
            depthExtent=interpolateDial(depthDial,[&](int value){return static_cast<float>(static_cast<int>(static_cast<float>(delayFrames)*depthRatio(value)));});
            depthFrames=static_cast<int>(depthExtent);
            updateScale();
            updatePhaseExtent();
        }
        void setRateDial(float dial) noexcept
        {
            rateDial=std::clamp(dial,0.0f,127.0f);
            periodExtent=interpolateDial(rateDial,[&](int value){return static_cast<int>(static_cast<float>(sampleRate)/rateHz(value));});
            period=static_cast<int>(periodExtent);
            coefficient=interpolateDial(rateDial,[&](int value){return modulationStep(rateHz(value),static_cast<float>(sampleRate));});
            updateScale();
            updatePhaseExtent();
        }
        void setLevelDial(float dial) noexcept {wet=std::clamp(dial,0.0f,127.0f)*(1.0f/127.0f);}
        void setEnabled(bool value) noexcept
        {
            if(value && !enabled)clearHistory();
            enabled=value;
        }
        void setOversampling(bool value) noexcept
        {
            if(value==oversampling)return;
            oversampling=value;
            fine->active=false;
            // On a live 1x -> higher switch seed half samples from the host history.
            if(value)std::copy_n(ring.get(),2*capacity,fine->odd.data());
        }
        bool setVoices(int voices) noexcept
        {
            if(voices!=1 && voices!=2 && voices!=4)return false;
            type=voices;return true;
        }
        void setFeedbackDial(float dial) noexcept
        {
            feedbackDial=std::clamp(dial,0.0f,127.0f);
            feedbackGain=static_cast<float>(feedbackDial-64)*(1.0f/64.0f)*.99f;
            const int old=tailFrames;
            const int repeats=feedbackGain==0 ? 0
                : static_cast<int>(std::log(1.0f/32768.0f)/std::log(std::abs(static_cast<float>(feedbackGain))));
            tailFrames=(repeats+2)*delayFrames;
            silentFrames=silentFrames>old ? tailFrames+1 : 0;
        }
        // Dry is the accumulated upstream stereo output. Optional send is the
        // separate delay contribution: ring input = send + dry * chorus level.
        void process(float* dry,const float* send,int frames,int* silent=nullptr) noexcept
        {
            const bool upstreamSilent=silent && *silent;
            if(!enabled)
            {
                if(send)
                {
                    if(upstreamSilent)std::copy_n(send,frames*2,dry);
                    else for(int i=0;i<frames*2;++i)dry[i]+=send[i];
                    if(silent)*silent=0;
                }
                return;
            }
            if(upstreamSilent && !send)
            {
                if(silentFrames>tailFrames)return;
                silentFrames+=frames;
            }
            else silentFrames=0;
            if(upstreamSilent)std::fill_n(dry,frames*2,1.0e-9f);
            if(silent)*silent=0;
            writeInput(dry,send,frames);
            if(phaseCos>initialCosine){phaseSin=0;phaseCos=initialCosine;}
            if(!oversampling)renderTaps<false>(dry,frames);
            // Both FIR delays and the interpolation neighbors must fit inside
            // the shortest tap. Leave 5% headroom for the recursive oscillator.
            else if(delayExtent-1.05f*phaseExtent>=2*lead+2)
                renderOversampled(dry,frames);
            else
            {
                // Finish the half samples that were waiting for future input.
                if(fine->active)
                    for(int i=write-lead;i<write-1;++i)interpolateShortTap(i);
                fine->active=false;
                renderTaps<true>(dry,frames);
            }
        }
        float getDelayFramesContinuous() const noexcept {return delayExtent;}
        float getPeriodContinuous() const noexcept {return periodExtent;}
        int getDelayFrames() const noexcept {return delayFrames;}
        int getDepthFrames() const noexcept {return depthFrames;}
        int getPeriod() const noexcept {return period;}
        float getCoefficient() const noexcept {return coefficient;}
        float getScale() const noexcept {return amplitudeScale;}
        int getTailFrames() const noexcept {return tailFrames;}
        int getSilentFrames() const noexcept {return silentFrames;}
        int getReadPosition() const noexcept {return read;}
        int getWritePosition() const noexcept {return write;}
        int getVoices() const noexcept {return type;}
        bool isEnabled() const noexcept {return enabled;}
        float getPhaseSin() const noexcept {return phaseSin;}
        float getPhaseCos() const noexcept {return phaseCos;}
    private:
        void writeInput(const float* dry,const float* send,int frames) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            // Write contiguous stereo spans on each side of a ring wrap.
            for(int i=0;i<frames;)
            {
                const int at=(write+i)&mask;
                const int count=std::min(frames-i,capacity-at);
                auto* dest=ring.get()+2*at;
                if(send)
                    for(int j=0;j<2*count;++j)dest[j]=dry[2*i+j]*wet+send[2*i+j];
                else
                    for(int j=0;j<2*count;++j)dest[j]=dry[2*i+j]*wet;
                i+=count;
            }
        }

        struct TapOffsets { float base,left,right; };
        struct Stereo { float left,right; };

        TapOffsets advanceModulation() noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float step=static_cast<float>(coefficient);
            phaseSin-=step*phaseCos;
            phaseCos+=phaseSin*step;
            return tapOffsets();
        }

        TapOffsets tapOffsets() const noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float base=-(delayExtent-delayFrames);
            const float left=base+phaseExtent*phaseSin;
            return {base,left,type==1 ? left : base+phaseExtent*phaseCos};
        }

        static Stereo mixVoices(Stereo main,Stereo mirror) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float leftCross=main.left*.1f+mirror.left*.9f;
            float leftMix=main.left*.9f+mirror.left*.1f;
            leftMix+=main.right*.7f;
            leftMix=mirror.right*.3f+leftMix;
            float rightMix=main.right*.3f+leftCross;
            rightMix+=mirror.right*.7f;
            return {leftMix,rightMix};
        }

        template<bool useFourPoint>
        Stereo hostMix(TapOffsets offset,Stereo taps) const noexcept
        {
            if(type!=4)return taps;
            return mixVoices(taps,{continuousTap<useFourPoint>(2.f*offset.base-offset.left,0),
                                   continuousTap<useFourPoint>(2.f*offset.base-offset.right,1)});
        }

        void interpolateShortTap(int index) noexcept
        {
            const int at=2*(index&mask),next=2*((index+1)&mask);
            for(int ch=0;ch<2;++ch)
                fine->odd[at+ch]=.5f*(ring[at+ch]+ring[next+ch]);
        }

        template<bool useFourPoint>
        void renderTaps(float* dry,int frames) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            for(int i=0;i<frames;++i)
            {
                const auto offset=advanceModulation();
                const float left=continuousTap<useFourPoint>(offset.left,0);
                const float right=continuousTap<useFourPoint>(offset.right,1);
                const auto mix=hostMix<useFourPoint>(offset,{left,right});
                dry[2*i]+=mix.left;
                dry[2*i+1]+=mix.right;
                // Feedback always uses the original pair, before the mirror taps.
                ring[2*write]+=left*feedbackGain;ring[2*write+1]+=right*feedbackGain;
                if constexpr(useFourPoint)interpolateShortTap(write-1);
                write=(write+1)&mask;read=(read+1)&mask;
            }
        }
        void updatePhaseExtent() noexcept
        {
            const int t0=static_cast<int>(timeDial),d0=static_cast<int>(depthDial),r0=static_cast<int>(rateDial);
            const float fractions[]{timeDial-t0,depthDial-d0,rateDial-r0};
            phaseExtent=0;
            for(int t=0;t<2;++t)for(int d=0;d<2;++d)for(int r=0;r<2;++r)
            {
                const int time=std::min(127,t0+t),depth=std::min(127,d0+d),speed=std::min(127,r0+r);
                const int delay=static_cast<int>(timeSeconds(time)*static_cast<float>(sampleRate));
                const int extent=static_cast<int>(static_cast<float>(delay)*depthRatio(depth));
                const int cycle=static_cast<int>(static_cast<float>(sampleRate)/rateHz(speed));
                const float scale=cycle>=2.0f*extent*pi ? 1.0f : static_cast<float>(cycle/(2.0f*extent*pi));
                const int amplitude=static_cast<int>(static_cast<float>(extent)*scale);
                const float weight=(t ? fractions[0] : 1.0f-fractions[0])*(d ? fractions[1] : 1.0f-fractions[1])*(r ? fractions[2] : 1.0f-fractions[2]);
                phaseExtent+=amplitude*weight;
            }
        }
        static float addCurvature(float linear,float fraction,float previous,float a,float b,float following) noexcept
        {
            const float left=previous-2.f*a+b;
            const float right=a-2.f*b+following;
            return linear + fraction*(fraction-1.f)/6.f
                *((2.f-fraction)*left+(1.f+fraction)*right);
        }

        template<bool useFourPoint>
        float continuousTap(float offset,int channel) const noexcept
        {
            // Keep the fractional offset independent of the integer ring cursor.
            // Adding the cursor first discards low fractional bits in Float32.
#if defined(__SSE2__) && !defined(__SSE4_1__)
            // SSE2 lacks a floor instruction. Correct truncation for negative
            // fractions within the bounded ring. Keep native floor on FMA targets
            // where changing this expression can affect interpolation rounding.
            const int truncated=static_cast<int>(offset);
            const int whole=truncated-(offset<truncated);
#else
            const float whole=std::floor(offset);
#endif
            const float fraction=offset-whole;
            const int index=(read+static_cast<int>(whole))&mask,next=(index+1)&mask;
            const float a=ring[2*index+channel],b=ring[2*next+channel];
            const float linear=a+(b-a)*fraction;
            if constexpr(useFourPoint)
            {
                if(fraction==0.0f)return linear;
                // The trailing cubic tap must precede the current write. Its
                // negative weight on an input still missing feedback can push
                // the gain of a very short feedback loop above unity.
                const int age=delayFrames-static_cast<int>(whole);
                if(age<2 || age>=mask || (age==2 && feedbackGain!=0.f))return linear;
                const float previous=ring[2*((index-1)&mask)+channel];
                const float following=ring[2*((next+1)&mask)+channel];
                return addCurvature(linear,fraction,previous,a,b,following);
            }
            return linear;
        }
        void updateScale() noexcept
        {
            const float extent=depthExtent;
            amplitudeScale=period>=2.0f*extent*pi ? 1.0f : static_cast<float>(period/(2.0f*extent*pi));
        }
        static constexpr float initialCosine=.9999f;
        // At 384 kHz the longest modulated tap reaches 2 * 30 ms (23040 frames).
        static constexpr int capacity=32768;
        static constexpr int mask=capacity-1;
        static constexpr float pi=3.14159265358979323846f;
        std::unique_ptr<float[]> ring=std::make_unique<float[]>(2*capacity);

        // The 33-tap half-band FIR has a center tap of .5 and zero even
        // sidelobes. Its eight nonzero pairs sum to .5 (Kaiser beta 6).
        static constexpr int lead=8;
        static constexpr float weights[lead]{
            .3150438153f,-.09633226801f,.04845061343f,-.02628176151f,
            .01384144931f,-.006639060302f,.002682986617f,-.0007657748614f
        };
        static constexpr int fineMask=4*lead-1;
        struct Projection { float cosine,sineScale; };
        // Unmodified input L/R and the previous odd wet output L/R.
        using FirFrame=std::array<float,4>;
        struct FineHistory
        {
            std::array<float,2*capacity> odd{};
            std::array<FirFrame,4*lead> fir{};
            std::array<Stereo,4*lead> feedback{};
            std::array<Stereo,lead> even{};
            Stereo lastOdd{};
            Projection ahead[2]{};
            float step{-1};
            bool active{};
        };
        std::unique_ptr<FineHistory> fine=std::make_unique<FineHistory>();

        void clearHistory() noexcept
        {
            std::fill_n(ring.get(),2*capacity,0.f);
            if(oversampling)fine->odd.fill(0.f);
            fine->active=false;
        }

        void prepareFineHistory() noexcept
        {
            if(!fine->active)
            {
                // Switching from a short tap or 1x: hold the current wet pair
                // through FIR startup. Previous host samples already include feedback.
                const auto offset=tapOffsets();
                const Stereo taps{continuousTap<true>(offset.left,0),continuousTap<true>(offset.right,1)};
                fine->lastOdd=hostMix<true>(offset,taps);
                fine->even.fill(fine->lastOdd);
                fine->feedback.fill({});
                for(int i=0;i<2*lead;++i)
                    fine->feedback[(2*write+i)&fineMask]={taps.left*feedbackGain,taps.right*feedbackGain};
                for(int i=write-2*lead;i<write;++i)
                {
                    const int at=2*(i&mask);
                    pushFir(i,{ring[at],ring[at+1]});
                }
                fine->active=true;
            }
            if(fine->step==coefficient)return;
            fine->step=coefficient;
            const double angle=2*std::asin(.5*coefficient);
            for(int k=0;k<2;++k)
            {
                const double phase=(lead+.5*k)*angle;
                fine->ahead[k]={static_cast<float>(std::cos(phase)),
                                static_cast<float>(std::sin(phase)/std::cos(.5*angle))};
            }
        }

        void pushFir(int index,Stereo input) noexcept
        {
            // Mirror the history so all eight symmetric pairs are contiguous
            // even when the cursor wraps.
            const int slot=index&(2*lead-1);
            fine->fir[slot]=fine->fir[slot+2*lead]={input.left,input.right,fine->lastOdd.left,fine->lastOdd.right};
        }

        Stereo resample() noexcept
        {
            // Input interpolation and output decimation use the same eight
            // weights. The newest odd output comes from the previous frame.
            pushFir(write,{ring[2*write],ring[2*write+1]});
            const int center=write-lead;
            const auto* mid=fine->fir.data()+(write&(2*lead-1))+lead;
            const auto even=fine->even[write&(lead-1)];
            FirFrame sum{0.f,0.f,.5f*even.left,.5f*even.right};
            for(int i=0;i<lead;++i)
                addSymmetricTap(sum,mid[-i],mid[1+i],weights[i]);
            const auto evenFeedback=fine->feedback[(2*write)&fineMask];
            ring[2*write]+=evenFeedback.left;
            ring[2*write+1]+=evenFeedback.right;
            const auto oddFeedback=fine->feedback[(2*center+1)&fineMask];
            fine->odd[2*(center&mask)]=2.f*sum[0]+oddFeedback.left;
            fine->odd[2*(center&mask)+1]=2.f*sum[1]+oddFeedback.right;
            return {sum[2],sum[3]};
        }

        struct TapPosition
        {
            int index;
            float fraction;
        };

        static TapPosition locateTap(int cursor,float offset) noexcept
        {
            const int truncated=static_cast<int>(offset);
            const int whole=truncated-(offset<truncated);
            return {cursor+whole,offset-whole};
        }

        float fineTap(TapPosition tap,int channel) const noexcept
        {
            const float* phases[]{ring.get(),fine->odd.data()};
            const auto sample=[&](int index) {
                if constexpr(SYNTH1X_STEREO_FIR)
                    return phases[index&1][(index&(2*mask))+channel];
                const auto* samples=(index&1) ? fine->odd.data() : ring.get();
                return samples[(index&(2*mask))+channel];
            };
            const int at=tap.index;
            const float f=tap.fraction;
            const float a=sample(at),b=sample(at+1);
            return addCurvature(a+(b-a)*f,f,sample(at-1),a,b,sample(at+2));
        }

        float fineTap(int cursor,float offset,int channel) const noexcept
        {
            return fineTap(locateTap(cursor,offset),channel);
        }

        void renderOversampled(float* dry,int frames) noexcept
        {
            prepareFineHistory();
            const float base=-2.f*(delayExtent-delayFrames),extent=2.f*phaseExtent;
            for(int i=0;i<frames;++i)
            {
                const auto wetMix=resample();
                advanceModulation();
                // Project the native staggered recurrence to both wet phases.
                // Reading ahead by the output FIR delay keeps dry audio aligned.
                const float ds=.5f*coefficient*phaseSin-phaseCos;
                const float dc=phaseSin-.5f*coefficient*phaseCos;
                const int from=2*(read+lead),to=2*(write+lead)&fineMask;
                // Locate both stereo pairs together so the fractional offsets
                // can be calculated four at a time, before the delay-line reads.
                std::array<TapPosition,4> primary,mirror;
                for(int k=0;k<2;++k)
                {
                    const auto [c,s]=fine->ahead[k];
                    const float left=extent*(phaseSin*c+ds*s);
                    const float right=type==1 ? left : extent*(phaseCos*c+dc*s);
                    if constexpr(!SYNTH1X_STEREO_FIR)
                    {
                        // Keep the original expression order on scalar builds
                        // where the compiler can fuse the four-voice mix.
                        const Stereo taps{fineTap(from+k,base+left,0),fineTap(from+k,base+right,1)};
                        fine->feedback[to+k]={taps.left*feedbackGain,taps.right*feedbackGain};
                        auto& output=k ? fine->lastOdd : fine->even[write&(lead-1)];
                        output=type==4
                            ? mixVoices(taps,{fineTap(from+k,base-left,0),fineTap(from+k,base-right,1)})
                            : taps;
                        continue;
                    }
                    primary[k*2]=locateTap(from+k,base+left);
                    primary[k*2+1]=locateTap(from+k,base+right);
                    if(type==4)
                    {
                        mirror[k*2]=locateTap(from+k,base-left);
                        mirror[k*2+1]=locateTap(from+k,base-right);
                    }
                }
                if constexpr(SYNTH1X_STEREO_FIR)
                {
                    for(int k=0;k<2;++k)
                    {
                        const Stereo taps{fineTap(primary[k*2],0),fineTap(primary[k*2+1],1)};
                        fine->feedback[to+k]={taps.left*feedbackGain,taps.right*feedbackGain};
                        auto& output=k ? fine->lastOdd : fine->even[write&(lead-1)];
                        output=type==4
                            ? mixVoices(taps,{fineTap(mirror[k*2],0),fineTap(mirror[k*2+1],1)})
                            : taps;
                    }
                }
                dry[2*i]+=wetMix.left;
                dry[2*i+1]+=wetMix.right;
                write=(write+1)&mask;read=(read+1)&mask;
            }
        }

        int sampleRate{44100},type{1},delayFrames{},depthFrames{},period{},read{},write{};
        float depthDial{},feedbackDial{64},depthExtent{},timeDial{},rateDial{};
        float delayExtent{},periodExtent{},phaseExtent{};
        int tailFrames{1},silentFrames{99999999};
        bool enabled{true},oversampling{};
        float coefficient{},amplitudeScale{1},feedbackGain{},wet{};
        // The recursive modulation clock and its block reset compare native
        // phase words. They are not audio samples or delay-line storage.
        float phaseSin{},phaseCos{initialCosine};
    };
}
