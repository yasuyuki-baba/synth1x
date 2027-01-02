#pragma once

#include "offline/RenderDiagnostics.h"

#include "audio/AudioTypes.h"
#include "Saturation.h"
#include "Lp24Kernel.h"
#include "DiodeKernel.h"
#include "StateVariableFilter.h"
#include "FilterLimiter.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace synth1x::dsp
{
    // The voice resolves modulation and tracking into a cutoff index per sample.
    class Filter
    {
    public:
        enum class Mode { LP12 = 0, LP24 = 1, HP12 = 2, BP12 = 3, Diode = 4 };

        void setSampleRate (float sr) noexcept
        {
            if(sr!=sampleRate)previousCutoff=-1.f;
            sampleRate=sr;
            nativeLimiter.prepare(sr,true);
            nativeLp24.prepare(static_cast<int>(sr),true);
        }
        void prepare (const ::synth1x::audio::ProcessSpec& spec)
        {
            sampleRate = spec.sampleRate;
            nativeLimiter.prepare(sampleRate);
            nativeLp24.prepare(static_cast<int>(sampleRate));
            reset();
        }
        void reset() noexcept
        {
            previousCutoff=-1.f;
            nativeStateVariable.reset();
            nativeLp24.reset();
            nativeDiode.reset();
            nativeLimiter.reset();
        }
        void configure (int type, float resonance, float drive = 0.0f) noexcept
        {
            const auto nextMode=static_cast<Mode>(std::clamp(type,0,4));
            if(nextMode!=mode)previousCutoff=-1.f;
            mode=nextMode;
            resonanceNorm = std::clamp (resonance, 0.0f, 1.0f);
            const float newSaturation = std::clamp (drive, 0.0f, 1.0f);
            if (newSaturation != saturation)
            {
                saturation = newSaturation;
                saturationCurve = saturationStrength (saturation);
            }
        }
        void finishNativeBlock() noexcept { nativeLimiter.finish(); }
        // SVF recurrence, limiter and LP24 state, for stopped/offline inspection.
        std::array<float,17> readNativeMemory() const noexcept
        {
            std::array<float,17> values{nativeStateVariable.getLow(),nativeStateVariable.getBand(),nativeLimiter.value()};
            nativeLp24.copyState(values.data()+3);return values;
        }
        float process (float input,float index) noexcept
        {
            const bool bypass = offline::bypassFilter();
            if(bypass)return input;
            float filtered;
            // The fifth serialized mode has its own nonlinear diode kernel.
            if(mode==Mode::Diode)
            {
                nativeDiode.configure(static_cast<int>(sampleRate),index,resonanceNorm);filtered=nativeDiode.process(input);
            }
            else if(mode==Mode::LP24)
            {
                nativeLp24.configure(index,resonanceNorm);filtered=nativeLp24.process(input);
            }
            else
            {
                nativeStateVariable.configure(sampleRate,index,resonanceNorm);
                filtered=nativeStateVariable.process(input,static_cast<int>(mode));
            }
            return finishSample(filtered);
        }

        // A projected LFO supplies its own start at discontinuities. Other
        // changes ramp from the preceding endpoint, holding the first target.
        struct Cutoff { float end,start=-1.f; };
        void renderOversampled(float* samples,int factor,Cutoff cutoff) noexcept;
#if SYNTH1X_DIODE_PAIR
        void renderOversampledPair(Filter& other,float* first,float* second,int factor,
                                   Cutoff left,Cutoff right) noexcept;
        static constexpr bool supportsPairedMode(int type) noexcept
        {
#if SYNTH1X_STEREO_SIMD
            return type>=static_cast<int>(Mode::LP12) && type<=static_cast<int>(Mode::Diode);
#else
            return type==static_cast<int>(Mode::Diode);
#endif
        }
        void renderPair(Filter& other,float* first,float* second,int frames,
                        const float* firstCutoff,const float* secondCutoff) noexcept
        {
            for(int start=0;start<frames;)
            {
                const float firstIndex=firstCutoff[start],secondIndex=secondCutoff[start];
                int end=start+1;
                while(end<frames && firstCutoff[end]==firstIndex && secondCutoff[end]==secondIndex)++end;
                renderPairRun(other,first+start,second+start,end-start,firstIndex,secondIndex);
                start=end;
            }
        }

        // Both cutoff indices stay fixed for the entire run.
        void renderPairRun(Filter& other,float* first,float* second,int frames,float firstIndex,float secondIndex) noexcept
        {
            const auto write=[&](int frame,float left,float right) {
                first[frame]=finishSample(left);
                second[frame]=other.finishSample(right);
            };
#if SYNTH1X_STEREO_SIMD
            if(mode==Mode::LP24)
            {
                nativeLp24.configure(firstIndex,resonanceNorm);
                other.nativeLp24.configure(secondIndex,other.resonanceNorm);
                nativeLp24.processPair(other.nativeLp24,first,second,frames,write);
                return;
            }
            if(mode!=Mode::Diode)
            {
                nativeStateVariable.configure(sampleRate,firstIndex,resonanceNorm);
                other.nativeStateVariable.configure(other.sampleRate,secondIndex,other.resonanceNorm);
                nativeStateVariable.processPair(other.nativeStateVariable,first,second,frames,static_cast<int>(mode),write);
                return;
            }
#endif
            nativeDiode.configure(static_cast<int>(sampleRate),firstIndex,resonanceNorm);
            other.nativeDiode.configure(static_cast<int>(other.sampleRate),secondIndex,other.resonanceNorm);
            nativeDiode.processPair(other.nativeDiode,first,second,frames,write);
        }

#endif
    private:
        float beginFrame(Cutoff cutoff) noexcept
        {
            const float start=cutoff.start>=0.f ? cutoff.start :
                (previousCutoff>=0.f ? previousCutoff : cutoff.end);
            previousCutoff=cutoff.end;
            return start;
        }
        float finishSample(float filtered) noexcept
        {
            const float output=nativeLimiter.process(filtered);
            return saturationCurve>0 ? saturate(output,saturationCurve) : output;
        }
        Mode mode {Mode::LP12};
        float sampleRate {44100.0f};
        float resonanceNorm {0.0f};
        float saturation {0.0f}, saturationCurve {0.0f};
        StateVariableFilter nativeStateVariable;
        Lp24Kernel nativeLp24;
        float previousCutoff {-1.f};
        DiodeKernel nativeDiode;
        FilterLimiter nativeLimiter;
    };
}
