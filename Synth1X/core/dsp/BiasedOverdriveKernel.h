#pragma once
#include "StereoFloat.h"
#include <array>
#include <type_traits>

namespace synth1x::dsp
{
    // Native type0 child0x6cb0/0x7f60: three biased, feedback-coupled
    // positive waveshapers with retained one-pole and DC-blocking state.
    class BiasedOverdriveKernel
    {
        template<class Sample>
        struct Stage
        {
            Sample bias{},high{},low{},shaped{};
        };
    public:
        static float shape(float value) noexcept
        {
            return value<0 ? 0.f : shapePositive(value);
        }
        void prepare(int rate,bool preserve) noexcept
        {
            if(!preserve)
            {
                stages={};configure(44100);
                // The native constructor settles both channels for600 frames
                // at44.1kHz before its later sample-rate setter changes poles.
                for(int i=0;i<600;++i){process(0,0);process(0,1);}
            }
            configure(rate);
        }
        float process(float value,int channel) noexcept
        {
            return step(value,stages[channel]);
        }
#if SYNTH1X_STEREO_SIMD
        using StereoState=std::array<Stage<StereoFloat>,3>;
        StereoState stereoState() const noexcept
        {
            StereoState state;
            for(std::size_t i=0;i<state.size();++i)
            {
                const auto& a=stages[0][i];
                const auto& b=stages[1][i];
                state[i]={{a.bias,b.bias},{a.high,b.high},{a.low,b.low},{a.shaped,b.shaped}};
            }
            return state;
        }
        void saveStereoState(const StereoState& state) noexcept
        {
            for(std::size_t i=0;i<state.size();++i)
            {
                const auto& s=state[i];
                const auto bias=s.bias.read(),high=s.high.read(),low=s.low.read(),shaped=s.shaped.read();
                for(int ch=0;ch<2;++ch)stages[ch][i]={bias[ch],high[ch],low[ch],shaped[ch]};
            }
        }
        StereoFloat process(StereoFloat value,StereoState& state) const noexcept
        {
            return step(value,state);
        }
#endif
    private:
        template<class Sample>
        static Sample shapePositive(Sample value) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const auto denominator=(value+.4f)*value*value*2.f+1.f;
            return -1.f/denominator+1.f;
        }
        template<class Sample>
        Sample step(Sample value,std::array<Stage<Sample>,3>& state) const noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            for(int stage=0;stage<3;++stage)
            {
                auto& s=state[stage];
                auto desired=1.f-s.shaped;
                if(stage==0)desired=desired*5.f;
                s.bias=(desired-s.bias)*biasCoefficient[stage]+s.bias;
                const auto previous=s.shaped;
                if constexpr(std::is_same_v<Sample,float>)s.shaped=shape(value+s.bias);
                else s.shaped=shapePositive((value+s.bias).nonnegative());
                value=((s.shaped-previous)+s.high)*highCoefficient;
                s.high=value;
                if(stage<2){s.low=(value-s.low)*lowCoefficient+s.low;value=s.low;}
            }
            return value;
        }
        void configure(int rate) noexcept
        {
            const double r=rate;
            biasCoefficient={static_cast<float>(540.3539364174444/r),static_cast<float>(829.3804605477054/r),static_cast<float>(1218.9379495928397/r)};
            highCoefficient=static_cast<float>(1.0/(194.77874452256717/r+1.0));
            // The low-pass pole is 1 - coefficient. Below the stable range
            // use the 22.05 kHz pole while keeping the other stages at host rate.
            constexpr double numerator=41035.483241189875;
            lowCoefficient=static_cast<float>(numerator/(2*r<=numerator ? 22050.0 : r));
        }
        std::array<std::array<Stage<float>,3>,2> stages{};
        std::array<float,3> biasCoefficient{};
        float highCoefficient=0,lowCoefficient=0;
    };
}
