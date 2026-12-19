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
    // One filter family for every source route. Coordinate adapters share the
    // same compatible mode kernels, limiter and saturation state.
    class Filter
    {
    public:
        enum class Mode { LP12 = 0, LP24 = 1, HP12 = 2, BP12 = 3, Diode = 4 };

        void setSampleRate (float sr) noexcept { sampleRate = sr; nativeLimiter.prepare(sr,true); nativeLp24.prepare(static_cast<int>(sr),true); }
        void prepare (const ::synth1x::audio::ProcessSpec& spec)
        {
            sampleRate = spec.sampleRate;
            nativeLimiter.prepare(sampleRate);
            nativeLp24.prepare(static_cast<int>(sampleRate));
            reset();
        }
        void reset() noexcept
        {
            nativeStateVariable.reset();
            nativeLp24.reset();
            nativeDiode.reset();
            nativeLimiter.reset();
        }
        void setParams (int type, float cutoff, float resonance, float amount,
                        float tracking, float drive = 0.0f) noexcept
        {
            mode = static_cast<Mode> (std::clamp (type, 0, 4));
            cutoffIndex = std::clamp (cutoff, 0.0f, 1023.0f);
            resonanceNorm = std::clamp (resonance, 0.0f, 1.0f);
            envelopeAmount = std::clamp (amount, -1.0f, 1.0f);
            keyboardTracking = tracking;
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
        float processNativeIndex (float input,float index) noexcept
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
#if SYNTH1X_DIODE_PAIR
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
        float processSample (float input, float envelope) noexcept
        {
            const bool bypass = offline::bypassFilter();
            if (bypass) return input;
            // Native LP24 inversions give 127/64 serialized cutoff steps per
            // signed amount step at full envelope, independently of base cutoff.
            const float index = std::clamp (cutoffIndex + 1023.0f
                * envelope * envelopeAmount + keyboardTracking, 0.0f, 1023.0f);
            return processNativeIndex(input,index);
        }
    private:
        float finishSample(float filtered) noexcept
        {
            const float output=nativeLimiter.process(filtered);
            return saturationCurve>0 ? saturate(output,saturationCurve) : output;
        }
        Mode mode {Mode::LP12};
        float sampleRate {44100.0f};
        float cutoffIndex {1023.0f}, resonanceNorm {0.0f};
        float envelopeAmount {0.0f}, keyboardTracking {0.0f}, saturation {0.0f}, saturationCurve {0.0f};
        StateVariableFilter nativeStateVariable;
        Lp24Kernel nativeLp24;
        DiodeKernel nativeDiode;
        FilterLimiter nativeLimiter;
    };
}
