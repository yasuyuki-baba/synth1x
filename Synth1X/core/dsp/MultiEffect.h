#pragma once
#include "CompressorKernel.h"
#include "DecimatorKernel.h"
#include "EffectSettings.h"
#include "OverdriveKernel.h"
#include "OversamplingSettings.h"
#include "RingModulatorKernel.h"
#include <algorithm>
#include <array>

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    class MultiEffect
    {
    public:
        void prepare(float rate,bool preserve=false) noexcept
        {
            sampleRate=rate;
            overdrive.prepare(static_cast<int>(rate*audioFactor),preserve,audioFactor>1);
            if(!preserve)
            {
                decimator.reset();
                compressor.reset();
                previous={-1,-1,-1};
            }
            ring.prepare(rate,preserve);
            compressor.prepare(rate);
        }

        void setOversamplingFactor(int factor) noexcept
        {
            if(audioFactor==factor || !OversamplingSettings::valid(factor))return;
            audioFactor=factor;
            overdrive.prepare(static_cast<int>(sampleRate*factor),false,factor>1);
            compressor.alignPhases();
        }

        void setDials(float first,float second,float third) noexcept
        {
            first=std::clamp(first,0.0f,127.0f);
            second=std::clamp(second,0.0f,127.0f);
            third=std::clamp(third,0.0f,127.0f);
            if(previous==std::array<float,3>{first,second,third})return;

            // Keep inactive effects ready for a type change without resetting their history.
            overdrive.setDials(first,second,third);
            if(first!=previous[0])ring.setFrequencyDial(first);
            decimator.setDials(first,second);
            mix=third*(1.0f/127.0f);
            compressor.setDials(first,second,third);
            previous={first,second,third};
        }

        bool process(MultiEffectType type,float* left,float* right,int count,bool silent,bool pauseEffectClock=false) noexcept
        {
            if(isDistortion(type))return overdrive.process(static_cast<int>(type),left,right,count,silent);
            if(silent)
            {
                if(type==MultiEffectType::Compressor)compressor.reset();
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
                case MultiEffectType::Decimator: decimator.process(left,right,count,mix,dry); break;
                case MultiEffectType::RingModulator: ring.process(left,right,count,mix,dry); break;
                case MultiEffectType::Compressor: compressor.process(left,right,count,audioFactor); break;
                default: break;
            }
            return false;
        }

        std::array<float,7> snapshot() const noexcept
        {
            const auto phase=ring.phase();
            return {mix,decimator.periodDial(),static_cast<float>(decimator.bitShift()),
                    phase[0],phase[1],ring.phaseStep(),static_cast<float>(decimator.clock())};
        }

        void resetCompressor() noexcept { compressor.reset(); }
        bool canOversampleRing() const noexcept { return mix>0 && ring.canOversample(); }
        std::array<float,2> ringPhase() const noexcept { return ring.phase(); }
        void restoreRingPhase(const std::array<float,2>& phase) noexcept { ring.restorePhase(phase); }
        void prepareOversampledRing(int count) noexcept { ring.prepareOversampled(count); }
        void processOversampledRing(float* left,float* right,int count) noexcept
        {
            ring.processOversampled(left,right,count,mix);
        }

    private:
        OverdriveKernel overdrive;
        DecimatorKernel decimator;
        RingModulatorKernel ring;
        CompressorKernel compressor;
        int audioFactor=1;
        float sampleRate=44100;
        float mix=0;
        std::array<float,3> previous{-1,-1,-1};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
