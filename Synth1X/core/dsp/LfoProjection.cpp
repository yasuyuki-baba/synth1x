#include "SharedModulationRuntime.h"
#include "ModulationEnvelope.h"
#include "FractionalDial.h"
#include "LfoRange.h"
#include "OscillatorConstants.h"
#include <algorithm>

namespace synth1x::dsp
{
    void SharedModulationRuntime::preparePulseWidths(float width,int offset,int count) noexcept
    {
        const float dial=fractionalDial(width);
        const float* pairs=sharedBlock.pulseEndpoints.data()+2*offset;
        auto* widths=sharedBlock.pulseWidths.data()+offset*oversamplingFactor;
        // Adjacent frames normally share a mapped width. Re-evaluate both
        // sides of a saw reset or a step from the other LFO.
        float end=0;
        for(int i=0;i<count;++i,pairs+=2,widths+=oversamplingFactor)
        {
            const float start=i && pairs[-1]==pairs[0] ? end : ModulationEnvelope::pulseWidthForDial(dial,pairs[0]);
            end=ModulationEnvelope::pulseWidthForDial(dial,pairs[1]);
            PulseWidthRead::prepareRamp(widths,oversamplingFactor,start,end);
        }
        sharedBlock.sharedPulseFactor=oversamplingFactor;
    }

    // Project smooth modulation from the clock before its native advance. The
    // other receivers keep the original held values and dispatch boundaries.
    void SharedModulationRuntime::addEndpoints(size_t slot,const SharedModulationSettings& settings,
                                                int offset,int count) noexcept
    {
        const auto& control=settings.lfos[slot];
        if(!control.on || control.amount<=0.f)return;
        const bool pulse=settings.pulseWidthReceiver && control.dest==LfoDestination::PulseWidth;
        const bool filter=settings.filterReceiver && control.dest==LfoDestination::Filter;
        if(!pulse && !filter)return;
        auto& pairs=pulse ? sharedBlock.pulseEndpoints : sharedBlock.filterEndpoints;
        float* endpoints=pairs.data()+2*offset;
        if(!pulse && !sharedBlock.filterProjectionActive)
        {
            std::fill_n(endpoints,2*count,0.f);
            sharedBlock.filterProjectionActive=true;
        }
        const auto& clock=slots[slot].clock;
        const int period=clock.period;
        const int wave=control.wave;
        // At very slow synchronized rates the native sine's 32-bit phase word
        // (counter << 11) wraps within a cycle. Preserve those queries verbatim.
        constexpr int sineWrap=1 << (32-11);
        if(wave>=3 || (wave==0 && period>sineWrap))
        {
            // This includes both random modes. Never query the RNG again.
            const float* held=sharedBlock.controls[slot].data()+offset;
            for(int i=0;i<count;++i)
            {
                endpoints[2*i]+=held[i];
                endpoints[2*i+1]+=held[i];
            }
            return;
        }

        // A held-only PWM route needs no per-sample width calculation.
        if(pulse)sharedBlock.pulseProjectionActive=true;
        const float depth=interpolateDial(fractionalDial(control.amount),[&](int dial) {
            return static_cast<float>(lfoDepthRange(control.dest,dial).second);
        });
        const int half=period/2;
        const auto value=[&](double tick) {
            if(wave==0)
            {
                const double phase=tick*(2048.0/period);
                const int index=static_cast<int>(phase);
                const float a=oscillatorSine[index],b=oscillatorSine[(index+1)&2047];
                const float delta=(b-a)*static_cast<float>(phase-index);
                return pulse ? depth*(a+delta) : (depth*.5f)*(1.f+a+delta);
            }
            const float unit=static_cast<float>(wave==1
                ? (tick<half ? tick/half : (period-tick)/(period-half))
                : 1.0-tick/period);
            return depth*(pulse ? 2.f*unit-1.f : unit);
        };

        // The ramp advances before each internal sample. Its first step must
        // land on the current tick, including the high side of a saw reset.
        const double step=1.0/oversamplingFactor;
        int counter=clock.counter;
        float previous=value((counter==0 && wave!=2 ? period : counter)-step);
        for(int i=0;i<count;++i)
        {
            endpoints[2*i]+=previous;
            previous=value(counter+1.0-step);
            endpoints[2*i+1]+=previous;
            if(++counter==period)
            {
                counter=0;
                if(wave==2)previous=value(-step);
            }
        }
    }
}
