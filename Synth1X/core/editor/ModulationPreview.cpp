#include "ModulationPreview.h"
#include "FilterPreview.h"
#include "../dsp/CutoffControl.h"
#include "../dsp/LfoRange.h"
#include "../dsp/ModulationEnvelope.h"

namespace synth1x::editor
{
namespace
{
ModulationRange onDial(float dial,float envelope,float low,float high)
{
    const float base=dial/127.f;
    return {std::clamp(envelope,-base,1.f-base),std::max(low,-base),std::min(high,1.f-base)};
}
}

ModulationPreview::ModulationPreview(const ModulationInput& input)
{
    // Add the two LFO ranges in receiver units before applying the dial
    // response. Their peaks need not actually coincide during playback.
    float filterDepth=0,pitchDepth=0,fmDepth=0,widthDepth=0;
    for(const auto& lfo:input.lfos)
    {
        if(!lfo.enabled || lfo.amount==0) continue;
        // The source uses one-based destinations. Legacy zero falls back to OSC2.
        const auto dest=lfo.destination>=1 && lfo.destination<=7
            ? LfoDestination(lfo.destination-1) : LfoDestination::Oscillator2;
        const float depth=dsp::interpolateDial(lfo.amount,[&](int dial) {
            return dsp::lfoDepthRange(dest,dial).second;
        });
        switch(dest)
        {
            case LfoDestination::Oscillator2:
            case LfoDestination::BothOscillators: pitchDepth+=depth; break;
            case LfoDestination::Filter: filterDepth+=depth; break;
            case LfoDestination::Fm: fmDepth+=depth; break;
            case LfoDestination::PulseWidth: widthDepth+=depth; break;
            default: break; // Amp and Pan modulate gains independently of their knobs.
        }
    }

    const FilterSweep sweep(input.cutoff,input.filterDepth);
    const float high=dsp::CutoffControl::target(sweep.base,0,0,0,filterDepth,0);
    cutoff=onDial(input.cutoff,(sweep.peak-sweep.base)/1023.f,0,(high-sweep.base)/1023.f);

    const auto& env=input.oscillatorEnvelope;
    const int destination=env.destination==1 || env.destination==2 ? env.destination : 0;
    const float peak=env.enabled ? dsp::ModulationEnvelope::peak(env.amount,destination)
                                   * (env.amount<64 ? -1.f : 1.f) : 0.f;

    // Pitch spans ten octaves at 128 control steps per octave.
    if(!input.noise)
        pitch=onDial(input.pitch,destination==0 ? peak/1280.f : 0.f,-pitchDepth/1280.f,pitchDepth/1280.f);
    if(!input.ring)
    {
        // FM moves towards the corresponding end of the dial before lookup.
        const float base=input.fm/127.f;
        const auto offset=[&](float control) {
            return std::clamp(control/512.f,-1.f,1.f)*(control<0 ? base : 1.f-base);
        };
        fm={destination==1 ? offset(peak) : 0.f,0,offset(fmDepth)};
    }
    if(input.pulse)
    {
        // PWM can extend beyond the manual half-cycle (1024 bins).
        const auto bins=[&](float control) {
            return dsp::ModulationEnvelope::pulseWidthForDial(input.width,control);
        };
        const float base=bins(0);
        const auto offset=[&](float control) { return (bins(control)-base)/1024.f; };
        width=onDial(input.width,destination==2 ? offset(peak) : 0.f,offset(-widthDepth),offset(widthDepth));
    }
}
}
