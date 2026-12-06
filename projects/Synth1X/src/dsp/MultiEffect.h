#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "OverdriveKernel.h"
#include "OversamplingSettings.h"
#include "EffectSettings.h"
#include "ControlTables.h"
#include "FractionalDial.h"
#include "ModulationStep.h"
#include "StereoFloat.h"
#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // Native MultiFX children: overdrive1/2, decimator, Ring and compressor.
    class MultiEffect
    {
    public:
        void prepare(float rate,bool preserve=false) noexcept
        {
            sampleRate=rate;overdrive.prepare(static_cast<int>(rate*audioFactor),preserve);
            if(!preserve){counter=0;held={};envelope={};cosine=0;sine=1;previous={-1,-1,-1};}
            updateFrequency(frequency);
            updateDynamics();
        }
        void setOversamplingFactor(int factor) noexcept
        {if(audioFactor!=factor){audioFactor=factor;overdrive.prepare(static_cast<int>(sampleRate*factor));}}
        void setDials(float first,float second,float third) noexcept
        {
            first=std::clamp(first,0.0f,127.0f);second=std::clamp(second,0.0f,127.0f);third=std::clamp(third,0.0f,127.0f);
            if(previous==std::array<float,3>{first,second,third})return;
            overdrive.setDials(first,second,third);
            if(first!=previous[0]){downsample=first;updateFrequency(interpolateDial(first,[](int value){return ringFrequencyWords[static_cast<size_t>(value)];}));}
            bits=static_cast<int>(second/8);mix=third*(1.0f/127.0f);
            const float thresholdDb=-20.0f-(first*(1.0f/127.0f))*40.0f;
            threshold=std::exp(thresholdDb*0.115129254758358f);
            makeup=std::exp(((-20.0f-thresholdDb)*-1.0f)*-0.115129254758358f);
            milliseconds=static_cast<float>(std::pow(2000.0f,static_cast<float>(std::sqrt(second*(1.0f/127.0f))))*0.1f);
            updateDynamics();
            level=std::exp(((third*(1.0f/127.0f))*30.0f)*0.115129254758358f-2.3025851249694824f);
            previous={first,second,third};
        }
        bool process(MultiEffectType type,float* left,float* right,int count,bool silent,bool pauseEffectClock=false) noexcept
        {
            if(isDistortion(type))return overdrive.process(static_cast<int>(type),left,right,count,silent);
            if(silent)
            {
                if(type==MultiEffectType::Compressor)envelope={};
                return true;
            }
            const float dry=1.0f-mix;
            if((type==MultiEffectType::Decimator || type==MultiEffectType::RingModulator) && pauseEffectClock)
            {
                for(int i=0;i<count;++i)
                {
                    left[i]*=dry;
                    if(right)right[i]*=dry;
                }
                return dry==0.0f;
            }
            switch(type)
            {
                case MultiEffectType::Decimator: processDecimator(left,right,count,dry); break;
                case MultiEffectType::RingModulator: processRing(left,right,count,dry); break;
                case MultiEffectType::Compressor: processCompressor(left,right,count); break;
                default: break;
            }
            return false;
        }
        std::array<float,7> snapshot() const noexcept{return {mix,static_cast<float>(downsample),static_cast<float>(bits),cosine,sine,step,static_cast<float>(counter)};}

        bool canOversampleRing() const noexcept
        {
            return mix>0 && frequency<sampleRate*.5f && step>-1.99f && step<1.99f;
        }

        std::array<float,2> ringPhase() const noexcept { return {cosine,sine}; }
        void restoreRingPhase(const std::array<float,2>& phase) noexcept
        { cosine=phase[0];sine=phase[1]; }

        void prepareOversampledRing(int count) noexcept
        {
            if(ringReadFactor!=count || ringReadStep!=step)
            {
                ringReadFactor=count;
                ringReadStep=step;
                const double halfStep=static_cast<double>(step)*.5;
                const double angle=2.*std::asin(halfStep);
                const double invQuadrature=1./std::sqrt(1.-halfStep*halfStep);
                for(int i=0;i<count;++i)
                {
                    // Match the host-rate modulator after the decimator's group delay.
                    const double phase=angle*(OversamplingSettings::decimationLatency(count)+i/static_cast<double>(count));
                    const double sin=std::sin(phase)*invQuadrature;
                    ringReadCosine[i]=static_cast<float>(std::cos(phase)+halfStep*sin);
                    ringReadSine[i]=static_cast<float>(-sin);
                }
            }
        }

        void processOversampledRing(float* left,float* right,int count) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            cosine-=step*sine;
            sine+=cosine*step;
            const float dry=1.0f-mix;
            for(int i=0;i<count;++i)
            {
                const float gain=mix*(cosine*ringReadCosine[i]+sine*ringReadSine[i])+dry;
                left[i]*=gain;
                right[i]*=gain;
            }
        }
    private:
        void processDecimator(float* left,float* right,int count,float dry) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const uint32_t mask=~uint32_t{0}<<static_cast<unsigned>(bits+1);
            const auto quantize=[mask](float value)
            {
                const int32_t word=static_cast<int32_t>(value*65536.0f);
                return static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(word)&mask))*(1.0f/65536.0f);
            };
#if SYNTH1X_STEREO_SIMD
            if(downsample==std::floor(downsample) && downsample>0.0f)
            {
                const auto period=static_cast<uint32_t>(downsample+1.0f);
                for(int start=0;start<count;)
                {
                    const auto frame=static_cast<uint32_t>(counter);
                    const auto position=frame%period;
                    if(position==0)held={quantize(left[start]),quantize(right ? right[start] : left[start])};
                    // Restart the capture grid at the native 32-bit clock wrap.
                    const auto untilWrap=(UINT64_C(1)<<32)-frame;
                    const auto n=static_cast<int>(std::min({untilWrap,static_cast<uint64_t>(period-position),
                                                           static_cast<uint64_t>(count-start)}));
                    // A held sample contributes the same wet value to the entire run.
                    const float leftWet=held[0]*mix,rightWet=held[1]*mix;
                    if(right)
                    {
                        for(int i=start;i<start+n;++i)
                        {
                            left[i]=leftWet+left[i]*dry;
                            right[i]=rightWet+right[i]*dry;
                        }
                    }
                    else
                        for(int i=start;i<start+n;++i)
                            left[i]=leftWet+left[i]*dry;
                    counter+=n;
                    start+=n;
                }
                return;
            }
#endif
            for(int i=0;i<count;++i)
            {
                if(captureFrame())held={quantize(left[i]),quantize(right ? right[i] : left[i])};
                left[i]=held[0]*mix+left[i]*dry;
                if(right)right[i]=held[1]*mix+right[i]*dry;
                ++counter;
            }
        }
        void processRing(float* left,float* right,int count,float dry) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            // The oscillator advances in order. The gain pass can vectorize across frames.
            for(int start=0;start<count;start+=64)
            {
                std::array<float,64> gains;
                const int n=std::min(count-start,64);
                for(int i=0;i<n;++i)
                {
                    cosine-=step*sine;
                    sine+=cosine*step;
                    gains[i]=mix*cosine+dry;
                }
                if(right)
                    for(int i=0;i<n;++i)
                    {
                        left[start+i]*=gains[i];
                        right[start+i]*=gains[i];
                    }
                else
                    for(int i=0;i<n;++i)
                        left[start+i]*=gains[i];
            }
        }
        template<class Sample,class Flush>
        static Sample compressSample(Sample input,Sample& state,Sample desired,Sample threshold,
                                     Sample coefficient,Sample gain,Flush flush) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            state=flush((state-desired)*coefficient+desired);
            return ((threshold*input)/(threshold+state))*gain;
        }

        void processCompressor(float* left,float* right,int count) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float gain=level*makeup;
#if SYNTH1X_STEREO_SIMD
            if(right && right!=left)
            {
                StereoFloat state(envelope[0],envelope[1]);
                const StereoFloat thresholdPair(threshold),pole(coefficient),gainPair(gain);
                for(int i=0;i<count;++i)
                {
                    const StereoFloat input(left[i],right[i]);
                    const auto desired=(input.absolute()-thresholdPair).nonnegative();
                    const auto output=compressSample(input,state,desired,thresholdPair,pole,gainPair,
                        [](StereoFloat value){return value.withoutSubnormals();}).read();
                    left[i]=output[0];
                    right[i]=output[1];
                }
                envelope=state.read();
                return;
            }
#endif
            const auto compress=[this,gain](float input,int channel)
            {
                const float desired=std::max(std::abs(input)-threshold,0.0f);
                return compressSample(input,envelope[channel],desired,threshold,coefficient,gain,
                    [](float value){return std::fpclassify(value)==FP_SUBNORMAL ? 0.0f : value;});
            };
            for(int i=0;i<count;++i)
            {
                left[i]=compress(left[i],0);
                if(right)right[i]=compress(right[i],1);
            }
        }
        bool captureFrame() const noexcept
        {
            // Integral dials follow the original wrapping 32-bit clock.
            if(downsample==std::floor(downsample))
                return static_cast<uint32_t>(counter)%static_cast<uint32_t>(downsample+1)==0;
            const double period=static_cast<double>(downsample)+1.0;
            const double frame=static_cast<double>(counter);
            return std::floor(frame/period)!=std::floor((frame-1.0)/period);
        }
        void updateDynamics() noexcept
        {
            coefficient=static_cast<float>(std::exp(-1.0f/((sampleRate*0.001f)*static_cast<float>(milliseconds))));
        }
        void updateFrequency(float value) noexcept
        {
            frequency=value;step=modulationStep(value,sampleRate);
            cosine=std::clamp(cosine,-1.0f,1.0f);
            const float next=std::sin(std::acos(cosine));sine=sine<0 ? -next : next;
        }
        int audioFactor=1;
        OverdriveKernel overdrive;
        float sampleRate=44100;
        float downsample=0;int bits=0;uint64_t counter=0;
        float mix=0,frequency=1000,cosine=0,sine=1,step=0;
        int ringReadFactor=0;
        float ringReadStep=0;
        std::array<float,16> ringReadCosine{},ringReadSine{};
        float threshold=1,makeup=1,level=1,milliseconds=1,coefficient=0;
        std::array<float,2> envelope{};
        std::array<float,2> held{};std::array<float,3> previous{-1,-1,-1};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
