#pragma once
#include "StereoFloat.h"
#include <algorithm>
#include <array>
#include <cmath>

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // Win64 CEq mode 0: raw callers 0x29f06/45/70 and coefficients 0xd4a0.
    class PeakEq
    {
    public:
        void prepare(float rate,bool preserve=false) noexcept
        {
            sampleRate=static_cast<int>(rate);
            if(!preserve)states={};
            setDials(frequencyDial,levelDial,qDial);
        }
        void reset() noexcept {states={};}
        void setDials(float frequency,float level,float q) noexcept
        {
            frequencyDial=std::clamp(frequency,0.0f,127.0f);levelDial=std::clamp(level,0.0f,127.0f);qDial=std::clamp(q,0.0f,127.0f);
            const float inverse127=1.0f/127.0f;
            frequencyHz=static_cast<float>(std::pow(320.0,static_cast<double>(frequencyDial*inverse127))*50.0);
            gainDb=static_cast<float>(levelDial-64)*inverse127*50.0f;
            quality=static_cast<float>(std::pow(10.0,static_cast<double>(qDial*inverse127)));
            const float amplitude=static_cast<float>(std::pow(10.0,static_cast<double>(gainDb*.05f)));
            const float omega=static_cast<float>(static_cast<double>(frequencyHz)*6.283185307179586);
            const float inverseRate=1.0f/static_cast<float>(sampleRate);
            float pole,zero;
            if(amplitude>=1.0f){pole=1.0f/(quality*2.0f);zero=pole*amplitude;}
            else {zero=1.0f/(quality*2.0f);pole=zero/amplitude;}
            // The DLL stores float(e) in a double constant, rather than using exp.
            constexpr double exponentialBase=2.7182817459106445;
            const float rz=static_cast<float>(std::pow(exponentialBase,static_cast<double>(-((inverseRate*omega)*zero))));
            const float rp=static_cast<float>(std::pow(exponentialBase,static_cast<double>(-((omega*inverseRate)*pole))));
            auto dampedAngular=[&](float damping,float radius,float decay) {
                const float square=static_cast<float>(std::pow(static_cast<double>(damping),2.0));
                float argument=std::sqrt(std::abs(1.0f-square));argument*=inverseRate;argument*=omega;
                const float angular=std::abs(damping)>1.0f ? static_cast<float>(std::cosh(static_cast<double>(argument))) : static_cast<float>(std::cos(static_cast<double>(argument)));
                if(std::isfinite(angular))return angular*(radius*-2.0f);
                // At low rates an overdamped section can form 0 * inf. Evaluate
                // -2 * base^decay * cosh(argument) as a sum of decaying exponentials.
                // Keep the original float arithmetic whenever its intermediate is finite.
                const double exponent=static_cast<double>(decay)*std::log(exponentialBase);
                return static_cast<float>(-(std::exp(exponent+static_cast<double>(argument))
                    +std::exp(exponent-static_cast<double>(argument))));
            };
            const float z1=dampedAngular(zero,rz,-((inverseRate*omega)*zero)),z2=static_cast<float>(std::pow(static_cast<double>(rz),2.0));
            a1=dampedAngular(pole,rp,-((omega*inverseRate)*pole));a2=static_cast<float>(std::pow(static_cast<double>(rp),2.0));
            const float angle=omega*inverseRate,c=static_cast<float>(std::cos(static_cast<double>(angle))),s=static_cast<float>(std::sin(static_cast<double>(angle)));
            const float poleReal=(a2+1.0f)*c+a1,poleImag=-((a2-1.0f)*s);
            const float poleReal2=static_cast<float>(std::pow(static_cast<double>(poleReal),2.0));
            const float poleImag2=static_cast<float>(std::pow(static_cast<double>(poleImag),2.0));
            const float zeroReal=(z2+1.0f)*c+z1,zeroImag=-((z2-1.0f)*s);
            const float zeroReal2=static_cast<float>(std::pow(static_cast<double>(zeroReal),2.0));
            const float zeroImag2=static_cast<float>(std::pow(static_cast<double>(zeroImag),2.0));
            b0=(std::sqrt(poleImag2+poleReal2)*amplitude)/std::sqrt(zeroImag2+zeroReal2);
            b1=b0*z1;b2=b0*z2;
        }
        float process(float input,int channel) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(levelDial==64)return input;
            auto& state=states[static_cast<size_t>(std::clamp(channel,0,1))];
            return step(input,state,b0,b1,b2,a1,a2);
        }
        std::array<float,8> snapshot() const noexcept {return {frequencyHz,gainDb,quality,b0,b1,b2,a1,a2};}
#if SYNTH1X_STEREO_SIMD
        void processStereo(float* left,float* right,int count) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(levelDial==64)return;
            State<StereoFloat> state{{states[0].x1,states[1].x1},{states[0].x2,states[1].x2},
                {states[0].y1,states[1].y1},{states[0].y2,states[1].y2}};
            const StereoFloat b0pair(b0),b1pair(b1),b2pair(b2),a1pair(a1),a2pair(a2);
            for(int i=0;i<count;++i)
            {
                const StereoFloat input(left[i],right[i]);
                const auto output=step(input,state,b0pair,b1pair,b2pair,a1pair,a2pair);
                const auto lanes=output.read();
                left[i]=lanes[0];right[i]=lanes[1];
            }
            const auto first=state.x1.read(),second=state.x2.read(),third=state.y1.read(),fourth=state.y2.read();
            for(int channel=0;channel<2;++channel)
                states[channel]={first[channel],second[channel],third[channel],fourth[channel]};
        }
#endif
    private:
        template<class Sample>
        struct State {Sample x1{},x2{},y1{},y2{};};

        template<class Sample>
        static Sample step(Sample input,State<Sample>& state,Sample b0,Sample b1,Sample b2,
                           Sample a1,Sample a2) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            Sample output=input*b0;
            output=output+state.x1*b1;
            output=output+state.x2*b2;
            output=output-state.y1*a1;
            output=output-state.y2*a2;
            state.x2=state.x1;
            state.x1=input;
            state.y2=state.y1;
            state.y1=output;
            return output;
        }
        std::array<State<float>,2> states {};
        int sampleRate=44100;
        float frequencyDial=64,levelDial=64,qDial=0;
        float frequencyHz=1000,gainDb=0,quality=1,b0=1,b1=0,b2=0,a1=0,a2=0;
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
