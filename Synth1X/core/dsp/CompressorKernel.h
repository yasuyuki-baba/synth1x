#pragma once
#include "OversamplingSettings.h"
#include "StereoFloat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    class CompressorKernel
    {
    public:
        void reset() noexcept { envelopes={}; }

        // Phase zero follows the host clock. Seed a new phase grid from
        // that envelope instead of reusing stale detector levels.
        void alignPhases() noexcept { envelopes.fill(envelopes.front()); }

        void prepare(float rate) noexcept
        {
            sampleRate=rate;
            updateDynamics();
        }

        void setDials(float first,float second,float third) noexcept
        {
            const float thresholdDb=-20.0f-(first*(1.0f/127.0f))*40.0f;
            threshold=std::exp(thresholdDb*0.115129254758358f);
            makeup=std::exp(((-20.0f-thresholdDb)*-1.0f)*-0.115129254758358f);
            milliseconds=static_cast<float>(std::pow(2000.0f,static_cast<float>(std::sqrt(second*(1.0f/127.0f))))*0.1f);
            updateDynamics();
            level=std::exp(((third*(1.0f/127.0f))*30.0f)*0.115129254758358f-2.3025851249694824f);
        }

        void process(float* left,float* right,int count,int factor) noexcept
        {
            if(factor==1)
                return processPhase(left,right,count,envelopes.front());

            // Each phase sees samples one host frame apart. This preserves the
            // attack on sharp peaks while applying gain before decimation.
            for(int i=0;i<count;++i)
                processPhase(left+i,right ? right+i : nullptr,1,envelopes[i & (factor-1)]);
        }

    private:
        using Envelope=std::array<float,2>;

        void processPhase(float* left,float* right,int count,Envelope& envelope) const noexcept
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
            const auto compress=[this,gain,&envelope](float input,int channel)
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

        void updateDynamics() noexcept
        {
            coefficient=static_cast<float>(std::exp(-1.0f/((sampleRate*0.001f)*static_cast<float>(milliseconds))));
        }

        float sampleRate=44100;
        float threshold=1,makeup=1,level=1,milliseconds=1,coefficient=0;
        std::array<Envelope,OversamplingSettings::factors.back()> envelopes{};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
