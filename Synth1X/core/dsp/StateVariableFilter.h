#pragma once
#include <algorithm>
#include <cmath>
#include "StereoFloat.h"

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // CVcf LP12/HP12/BP12, native SSE branch with output-only high-resonance clipping (0x38300 / 0x38c3e).
    // This is two Chamberlin updates using the same input, not a TPT filter.
    class StateVariableFilter
    {
    public:
        void reset() noexcept { low=band=0; }
        void configure (float sampleRate,float index,float resonance) noexcept
        {
            index=std::clamp(index,0.0f,1023.0f);
            if (sampleRate==lastRate && index==lastIndex && resonance==lastResonance) return;
            if(sampleRate!=lastRate || index!=lastIndex)
            {
                // Coefficient preparation keeps its double intermediates; storage and recurrence stay Float32.
                const float exponent=static_cast<float>(index)*(1.0f/1024.0f);
                const float frequency=static_cast<float>(std::exp(std::log(1066.6666666666667)*static_cast<double>(exponent))*15.0);
                const double boundedFrequency=std::min(static_cast<double>(frequency),static_cast<double>(sampleRate)*.5);
                frequencyCoefficient=static_cast<float>(2.0*std::sin(boundedFrequency*3.141592653589793/(static_cast<int>(sampleRate)*2)));
            }
            lastRate=sampleRate;lastIndex=index;lastResonance=resonance;
            configureCoefficients(frequencyCoefficient,resonance);
        }
        void configureCoefficients (float coefficient,float resonance) noexcept
        {
            clipping=static_cast<float>(resonance)>0.9f;
            const float r=std::clamp(resonance,0.0f,1.0f);
            damping=r-1.0f;
            // The Chamberlin step is stable when f^2-2*damping*f < 4.
            // Keep the existing coefficient whenever it is inside that domain;
            // low-rate/high-cutoff inputs must not cross the marginal pole.
            const float d=damping;
            const float limit=std::nextafter(static_cast<float>(d+std::sqrt(d*d+4.0f)),0.0f);
            f=std::min(coefficient,limit);
            gain=static_cast<float>(1.0-static_cast<double>(r)*.7);
        }
        float process (float input,int mode=0) noexcept { return processAt(input,mode,f); }
        float processAt(float input,int mode,float frequency) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const float output=step(input,low,band,frequency,damping,gain,mode);
            return clipping ? std::clamp(output,-20.0f,20.0f) : output;
        }
#if SYNTH1X_STEREO_SIMD
        template<class WriteFrame>
        void processPair(StateVariableFilter& other,const float* first,const float* second,
                         int frames,int mode,WriteFrame write) noexcept
        {
            const StereoFloat frequency(f,other.f);
            processPairAt(other,first,second,frames,mode,write,[frequency](int) {return frequency;});
        }
        template<class WriteFrame,class Frequency>
        void processPairAt(StateVariableFilter& other,const float* first,const float* second,
                           int frames,int mode,WriteFrame write,Frequency frequency) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const StereoFloat decay(damping,other.damping),scale(gain,other.gain);
            StereoFloat lows(low,other.low),bands(band,other.band);
            const bool clipOutput=clipping || other.clipping;
            const auto clip=StereoFloat::mask(clipping,other.clipping);
            for(int frame=0;frame<frames;++frame)
            {
                auto output=step(StereoFloat(first[frame],second[frame]),lows,bands,frequency(frame),decay,scale,mode);
                if(clipOutput)
                    output=StereoFloat::select(clip,output.clamped(-20.0f,20.0f),output);
                const auto samples=output.read();
                write(frame,samples[0],samples[1]);
            }
            const auto lowState=lows.read(),bandState=bands.read();
            low=lowState[0];other.low=lowState[1];
            band=bandState[0];other.band=bandState[1];
        }
#endif
        float getCoefficient() const noexcept { return f; }
        float getGain() const noexcept { return gain; }
        float getLow() const noexcept { return low; }
        float getBand() const noexcept { return band; }
    private:
        template<class Sample>
        static Sample step(Sample input,Sample& low,Sample& band,
                           Sample f,Sample damping,Sample gain,int mode) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const Sample scaled=input*gain;
            low=low+f*band;
            Sample high=(scaled-low)+damping*band;
            band=band+f*high;
            low=low+f*band;
            high=(scaled-low)+damping*band;
            band=band+f*high;
            return mode==2 ? high : mode==3 ? band : low;
        }

        float lastRate {-1}; float lastIndex {-1}; float lastResonance {-1};
        bool clipping {};
        float frequencyCoefficient{},f {},damping {-1},gain {1},low {},band {};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
