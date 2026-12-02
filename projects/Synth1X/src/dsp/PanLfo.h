#pragma once
#include <algorithm>
#include <cmath>
#include "StereoBalance.h"
#include "StereoFloat.h"

namespace synth1x::dsp
{
    // CBal 0x15e10: cubic modulation and a two-millisecond half-life.
    class PanLfo
    {
    public:
        void prepare(float rate,bool preserve=false) noexcept
        {
            const float interval=static_cast<float>(static_cast<int>(rate))*0.0020000000949949026f;
            coefficient=static_cast<float>(1.0-std::pow(0.5,1.0/static_cast<double>(interval)));
            if(!preserve)left=right=0;
        }
        static float curve(float value) noexcept
        {
            const float x=value+(value<0 ? 1.0f : -1.0f);
            const float cubic=(x*x)*x;
            return value<0 ? cubic : static_cast<float>(static_cast<double>(cubic)*0.5+1.5);
        }
        void process(float& l,float& r,float control,float pan) noexcept
        {
            const float x=static_cast<float>(control)*(1.0f/64.0f);
            const auto balance=StereoBalance::gains(pan);
            const float targetL=curve(x)*balance.left;
            const float targetR=curve(-x)*balance.right;
            left+=(targetL-left)*coefficient;right+=(targetR-right)*coefficient;
            l*=left;r*=right;
        }

        void processBlock(float* l,float* r,int frames,const float* first,const float* second,float pan) noexcept
        {
            const auto control=[=](int frame) noexcept {
                return (first ? first[frame] : 0.0f)+(second ? second[frame] : 0.0f);
            };
            // Preserve the established scalar rounding on fused targets.
#if SYNTH1X_STEREO_SIMD && ((!defined(__aarch64__) && !defined(_M_ARM64) && !defined(__FMA__)) || defined(SYNTH1X_STEREO_STRICT_FP))
            const auto balance=StereoBalance::gains(pan);
            StereoFloat gain(left,right);
            const StereoFloat step(coefficient),level(balance.left,balance.right);
            for(int i=0;i<frames;++i)
            {
                const float x=control(i)*(1.0f/64.0f);
                const auto target=StereoFloat(curve(x),curve(-x))*level;
                gain+=(target-gain)*step;
                const auto sample=(StereoFloat(l[i],r[i])*gain).read();
                l[i]=sample[0];r[i]=sample[1];
            }
            const auto state=gain.read();
            left=state[0];right=state[1];
#else
            for(int i=0;i<frames;++i)process(l[i],r[i],control(i),pan);
#endif
        }

        float left {},right {},coefficient {};
    };
}
