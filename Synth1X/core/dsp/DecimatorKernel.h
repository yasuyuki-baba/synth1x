#pragma once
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
    class DecimatorKernel
    {
    public:
        void reset() noexcept
        {
            counter=0;
            held={};
        }

        void setDials(float period,float resolution) noexcept
        {
            downsample=period;
            bits=static_cast<int>(resolution/8);
        }

        float periodDial() const noexcept { return downsample; }
        int bitShift() const noexcept { return bits; }
        uint64_t clock() const noexcept { return counter; }

        void process(float* left,float* right,int count,float mix,float dry) noexcept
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
    private:
        bool captureFrame() const noexcept
        {
            // Integral dials follow the original wrapping 32-bit clock.
            if(downsample==std::floor(downsample))
                return static_cast<uint32_t>(counter)%static_cast<uint32_t>(downsample+1)==0;
            const double period=static_cast<double>(downsample)+1.0;
            const double frame=static_cast<double>(counter);
            return std::floor(frame/period)!=std::floor((frame-1.0)/period);
        }

        float downsample=0;
        int bits=0;
        uint64_t counter=0;
        std::array<float,2> held{};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
