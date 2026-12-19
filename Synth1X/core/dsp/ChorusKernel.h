#pragma once

#include <algorithm>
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
            amplitudeScale=period>=2.0f*depthFrames*pi ? 1.0f : static_cast<float>(period/(2.0f*depthFrames*pi));
            depthExtent=static_cast<float>(depthFrames);
            updateContinuousCoordinates();
            setFeedbackDial(feedback);
            wet=static_cast<float>(level)*(1.0f/127.0f);
            write=static_cast<int>((read+delayFrames)&mask);
            return true;
        }
        void reset() noexcept
        {
            std::fill_n(ring.get(),2*capacity,0.f);read=0;write=delayFrames&mask;phaseSin=0;phaseCos=initialCosine;silentFrames=tailFrames+1;
        }
        void setTimeDial(float dial) noexcept
        {
            timeDial=std::clamp(dial,0.0f,127.0f);
            delayExtent=interpolateFrames(timeDial,[&](int value){return static_cast<int>(timeSeconds(value)*static_cast<float>(sampleRate));});
            delayFrames=static_cast<int>(delayExtent);
            setDepthDial(depthDial);write=(read+delayFrames)&mask;setFeedbackDial(feedbackDial);
        }
        void setDepthDial(float dial) noexcept
        {
            depthDial=std::clamp(dial,0.0f,127.0f);
            depthExtent=interpolateDial(depthDial,[&](int value){return static_cast<float>(static_cast<int>(static_cast<float>(delayFrames)*depthRatio(value)));});
            depthFrames=static_cast<int>(depthExtent);
            updateScale();updateContinuousCoordinates();
        }
        void setRateDial(float dial) noexcept
        {
            rateDial=std::clamp(dial,0.0f,127.0f);
            periodExtent=interpolateFrames(rateDial,[&](int value){return static_cast<int>(static_cast<float>(sampleRate)/rateHz(value));});
            period=static_cast<int>(periodExtent);
            coefficient=interpolateDial(rateDial,[&](int value){return modulationStep(rateHz(value),static_cast<float>(sampleRate));});
            updateScale();updateContinuousCoordinates();
        }
        void setLevelDial(float dial) noexcept {wet=std::clamp(dial,0.0f,127.0f)*(1.0f/127.0f);}
        void setEnabled(bool value) noexcept
        {
            if(value && !enabled)std::fill_n(ring.get(),2*capacity,0.f);
            enabled=value;
        }
        void setFourPointInterpolation(bool value) noexcept {fourPoint=value;}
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
            if(fourPoint)renderTaps<true>(dry,frames);
            else renderTaps<false>(dry,frames);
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

        TapOffsets advanceModulation() noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float step=static_cast<float>(coefficient);
            phaseSin-=step*phaseCos;
            phaseCos+=phaseSin*step;
            const float base=-(delayExtent-delayFrames);
            const float left=base+phaseExtent*phaseSin;
            return {base,left,type==1 ? left : base+phaseExtent*phaseCos};
        }

        template<bool useFourPoint>
        void mixFourVoices(float* dry,TapOffsets offset,float left,float right) const noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float mirrorLeft=continuousTap<useFourPoint>(2.0f*offset.base-offset.left,0);
            const float mirrorRight=continuousTap<useFourPoint>(2.0f*offset.base-offset.right,1);
            const float leftCross=left*.1f+mirrorLeft*.9f;
            float leftMix=left*.9f+mirrorLeft*.1f;
            leftMix+=right*.7f;
            leftMix=mirrorRight*.3f+leftMix;
            float rightMix=right*.3f+leftCross;
            rightMix+=mirrorRight*.7f;
            dry[0]=leftMix+dry[0];
            dry[1]=rightMix+dry[1];
        }

        template<bool useFourPoint>
        void renderTaps(float* dry,int frames) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(phaseCos>initialCosine){phaseSin=0;phaseCos=initialCosine;}
            for(int i=0;i<frames;++i)
            {
                const auto offset=advanceModulation();
                const float left=continuousTap<useFourPoint>(offset.left,0);
                const float right=continuousTap<useFourPoint>(offset.right,1);
                if(type==4)mixFourVoices<useFourPoint>(dry+2*i,offset,left,right);
                else
                {
                    dry[2*i]+=left;
                    dry[2*i+1]+=right;
                }
                // Feedback always uses the original pair, before the mirror taps.
                ring[2*write]+=left*feedbackGain;ring[2*write+1]+=right*feedbackGain;
                write=(write+1)&mask;read=(read+1)&mask;
            }
        }
        template<class Mapping> static float interpolateFrames(float dial,Mapping mapping) noexcept
        {
            const int low=static_cast<int>(dial);const float first=mapping(low);
            if(dial==low || low==127)return first;
            return first+(static_cast<float>(mapping(low+1))-first)*(dial-low);
        }
        void updateContinuousCoordinates() noexcept
        {
            delayExtent=interpolateFrames(timeDial,[&](int value){return static_cast<int>(timeSeconds(value)*static_cast<float>(sampleRate));});
            periodExtent=interpolateFrames(rateDial,[&](int value){return static_cast<int>(static_cast<float>(sampleRate)/rateHz(value));});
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
                // Keep additional taps within the available delay history.
                const int age=delayFrames-static_cast<int>(whole);
                if(age<2 || age>=mask)return linear;
                const float previous=ring[2*((index-1)&mask)+channel];
                const float following=ring[2*((next+1)&mask)+channel];
                const float leftCurvature=previous-2.0f*a+b;
                const float rightCurvature=a-2.0f*b+following;
                return linear + fraction*(fraction-1.0f)/6.0f
                    *((2.0f-fraction)*leftCurvature+(1.0f+fraction)*rightCurvature);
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
        int sampleRate{44100},type{1},delayFrames{},depthFrames{},period{},read{},write{};
        float depthDial{},feedbackDial{64},depthExtent{},timeDial{},rateDial{};
        float delayExtent{},periodExtent{},phaseExtent{};
        int tailFrames{1},silentFrames{99999999};
        bool enabled{true},fourPoint{};
        float coefficient{},amplitudeScale{1},feedbackGain{},wet{};
        // The recursive modulation clock and its block reset compare native
        // phase words. They are not audio samples or delay-line storage.
        float phaseSin{},phaseCos{initialCosine};
    };
}
