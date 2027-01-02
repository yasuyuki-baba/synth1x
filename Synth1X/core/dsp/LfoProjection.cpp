#include "SharedModulationRuntime.h"
#include "ModulationEnvelope.h"
#include "FractionalDial.h"
#include "OscillatorConstants.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace synth1x::dsp
{
    void SharedModulationRuntime::preparePulseWidths(float width,int offset,int count) noexcept
    {
        const float dial=fractionalDial(width);
        const float* pairs=sharedBlock.pulseEndpoints.data()+2*offset;
        auto* widths=sharedBlock.pulseWidths.data()+offset*oversamplingFactor;
        const int source=static_cast<int>(dial);
        const float base=source*(1.f/127.f);
        // With an integer width dial the mapping is linear between
        // consecutive control knots. Reuse the segment until we leave it.
        float knot=std::numeric_limits<float>::infinity();
        float low=0.f,range=0.f;
        const auto mapped=[&](float control) {
            if(dial!=source)return ModulationEnvelope::pulseWidthForDial(dial,control);
            if(control<knot || control>=knot+1.f)
            {
                const int at=static_cast<int>(std::floor(control));
                knot=static_cast<float>(at);
                low=ModulationEnvelope::pulseWidthBins(base,at);
                range=ModulationEnvelope::pulseWidthBins(base,at+1)-low;
            }
            return low+range*(control-knot);
        };
        // At a saw reset or a held step the next start is independent.
        float end=0;
        for(int i=0;i<count;++i,pairs+=2,widths+=oversamplingFactor)
        {
            const float start=i && pairs[-1]==pairs[0] ? end : mapped(pairs[0]);
            end=mapped(pairs[1]);
            PulseWidthRead::prepareRamp(widths,oversamplingFactor,start,end);
        }
        sharedBlock.sharedPulseFactor=oversamplingFactor;
    }

    // Project modulation from the clock before its native advance. The
    // other receivers keep the original held values and dispatch boundaries.
    void SharedModulationRuntime::projectLfo(size_t slot,const SharedModulationSettings& settings,
                                             int offset,int count,float depth) noexcept
    {
        const auto& control=settings.lfos[slot];
        if(!control.on || control.amount<=0.f)return;
        const bool pulse=settings.pulseWidthReceiver && control.dest==LfoDestination::PulseWidth;
        const bool filter=settings.filterReceiver && control.dest==LfoDestination::Filter;
        const bool pitch=settings.pitchReceiver && (control.dest==LfoDestination::BothOscillators
            || control.dest==LfoDestination::Oscillator2);
        const bool amp=control.dest==LfoDestination::Amplitude;
        if(!pulse && !filter && !pitch && !amp)return;
        const auto& clock=slots[slot].clock;
        const int period=clock.period;
        const int wave=control.wave;
        // At very slow synchronized rates the native sine's 32-bit phase word
        // (counter << 11) wraps within a cycle. Preserve those queries verbatim.
        constexpr int sineWrap=1 << (32-11);
        const bool wrappedSine=wave==0 && period>sineWrap;
        if(amp && (wrappedSine || period<2 || depth<=0.f))return;
        const bool heldShape=wave>=3 || wrappedSine;
        const int half=period/2;
        const bool unipolar=filter || amp;
        // Random draws and their direction belong to the native clock. The
        // dispatcher splits the span before the next draw. Read both endpoints
        // once, including retained targets from before a depth edit.
        float randomStart=0.f,randomDelta=0.f;
        if(!pitch && wave>=4)
        {
            const float dial=fractionalDial(control.amount);
            randomStart=random.query(slot,0,period,1,dial).first;
            randomDelta=random.query(slot,period-1,period,1,dial).first-randomStart;
        }
        const auto value=[&](double tick) {
            if(wave==0)
            {
                const double phase=tick*(2048.0/period);
                const int index=static_cast<int>(phase);
                const float a=oscillatorSine[index&2047],b=oscillatorSine[(index+1)&2047];
                const float delta=(b-a)*static_cast<float>(phase-index);
                return unipolar ? (depth*.5f)*(1.f+a+delta) : depth*(a+delta);
            }
            const float unit=static_cast<float>(wave==1
                ? (tick<half ? tick/half : (period-tick)/(period-half))
                : 1.0-tick/period);
            return depth*(unipolar ? unit : 2.f*unit-1.f);
        };

        if(pitch)
        {
            if(heldShape)return;
            // Estimate the frame's pitch at its midpoint. The oscillator
            // still advances phase once, using that pitch for all substeps.
            sharedBlock.pitchProjected[slot]=true;
            auto* midpoints=sharedBlock.pitchMidpoints[slot].data()+offset;
            int counter=clock.counter;
            for(int i=0;i<count;++i)
            {
                midpoints[i]=value(counter+0.5);
                if(++counter==period)counter=0;
            }
            return;
        }

        auto& pairs=amp ? sharedBlock.ampEndpoints[slot]
                        : pulse ? sharedBlock.pulseEndpoints : sharedBlock.filterEndpoints;
        float* endpoints=pairs.data()+2*offset;
        if(filter && !sharedBlock.filterProjectionActive)
        {
            std::fill_n(endpoints,2*count,0.f);
            sharedBlock.filterProjectionActive=true;
        }
        if(wrappedSine)
        {
            const float* held=sharedBlock.controls[slot].data()+offset;
            for(int i=0;i<count;++i)
            {
                endpoints[2*i]+=held[i];
                endpoints[2*i+1]+=held[i];
            }
            return;
        }

        // Reuse the native widths while both projected endpoints agree
        // with the existing control, regardless of waveform.
        const float* held=sharedBlock.controls[slot].data()+offset;
        bool movePulse=sharedBlock.pulseProjectionActive;
        if(amp)sharedBlock.ampProjected[slot]=true;
        // The ramp advances before each internal sample. Its first step must
        // land on the current tick, including the high side of a saw reset.
        const double step=1.0/oversamplingFactor;
        int counter=clock.counter;
        const auto sample=[&](double tick) {
            if(wave==3)
            {
                if(amp)return counter<half ? 0.f : depth;
                return counter<half ? depth : (filter ? 0.f : -depth);
            }
            if(wave>=4)return randomStart+randomDelta*static_cast<float>(tick/period);
            return amp ? depth-value(tick) : value(tick);
        };
        float previous=sample((counter==0 && wave<2 ? period : counter)-step);
        for(int i=0;i<count;++i)
        {
            const float end=sample(counter+1.0-step);
            if(amp)
            {
                endpoints[2*i]=previous;
                endpoints[2*i+1]=end;
            }
            else
            {
                if(pulse && !movePulse)movePulse=previous!=held[i] || end!=held[i];
                endpoints[2*i]+=previous;
                endpoints[2*i+1]+=end;
            }
            previous=end;
            if(++counter==period)counter=0;
            // Start on the new side of a discontinuity, with no crossfade.
            if((counter==0 && wave>=2) || (wave==3 && counter==half))
                previous=sample(counter-step);
        }
        if(pulse)sharedBlock.pulseProjectionActive=movePulse;
    }
}
