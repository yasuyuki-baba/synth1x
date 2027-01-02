#include "SharedModulationRuntime.h"
#include "FractionalDial.h"
#include "LfoRange.h"
#include "OscillatorConstants.h"
#include <algorithm>

namespace synth1x::dsp
{
    // Project a filter receiver from the clock before its native advance. The
    // other receivers keep the original held values and dispatch boundaries.
    void SharedModulationRuntime::addFilterEndpoints(size_t slot,const LfoSettings& control,
                                                      int offset,int count) noexcept
    {
        if(!control.on || control.dest!=LfoDestination::Filter || control.amount<=0.f)return;
        float* endpoints=sharedBlock.filterEndpoints.data()+2*offset;
        if(!sharedBlock.filterProjectionActive)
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

        const float depth=interpolateDial(fractionalDial(control.amount),[](int dial) {
            return static_cast<float>(lfoDepthRange(LfoDestination::Filter,dial).second);
        });
        const int half=period/2;
        const auto value=[&](double tick) {
            if(wave==0)
            {
                const double phase=tick*(2048.0/period);
                const int index=static_cast<int>(phase);
                const float a=oscillatorSine[index],b=oscillatorSine[(index+1)&2047];
                return (depth*.5f)*(1.f+a+(b-a)*static_cast<float>(phase-index));
            }
            if(wave==1)
                return depth*static_cast<float>(tick<half ? tick/half : (period-tick)/(period-half));
            return depth*static_cast<float>(1.0-tick/period);
        };

        // The ramp advances before each internal sample. Its first step must
        // land on the current tick, including the high side of a saw reset.
        const double step=1.0/filterFactor;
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
