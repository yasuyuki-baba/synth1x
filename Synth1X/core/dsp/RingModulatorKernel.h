#pragma once
#include "ControlTables.h"
#include "FractionalDial.h"
#include "ModulationStep.h"
#include "OversamplingSettings.h"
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
    class RingModulatorKernel
    {
    public:
        void prepare(float rate,bool preserve) noexcept
        {
            sampleRate=rate;
            if(!preserve)restorePhase({0,1});
            updateFrequency(frequency);
        }

        void setFrequencyDial(float dial) noexcept
        {
            updateFrequency(interpolateDial(dial,[](int value) {
                return ringFrequencyWords[static_cast<size_t>(value)];
            }));
        }

        float phaseStep() const noexcept { return step; }

        bool canOversample() const noexcept
        {
            return frequency<sampleRate*.5f && step>-1.99f && step<1.99f;
        }

        std::array<float,2> phase() const noexcept { return {cosine,sine}; }
        void restorePhase(const std::array<float,2>& phase) noexcept
        { cosine=phase[0];sine=phase[1]; }

        void prepareOversampled(int count) noexcept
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

        void processOversampled(float* left,float* right,int count,float mix) noexcept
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

        void process(float* left,float* right,int count,float mix,float dry) noexcept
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
    private:
        void updateFrequency(float value) noexcept
        {
            frequency=value;step=modulationStep(value,sampleRate);
            cosine=std::clamp(cosine,-1.0f,1.0f);
            const float next=std::sin(std::acos(cosine));sine=sine<0 ? -next : next;
        }

        float sampleRate=44100;
        float frequency=1000,cosine=0,sine=1,step=0;
        int ringReadFactor=0;
        float ringReadStep=0;
        std::array<float,16> ringReadCosine{},ringReadSine{};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
