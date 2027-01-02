#include "OscillatorAudioRenderer.h"
#include "FrequencyModulation.h"

namespace synth1x::dsp
{
    // Interpolate the combined modulation before mapping it to pulse width.
    // A frame inside one knot interval can reuse the two mapped widths.
    static void preparePulseDecay(PulseWidthRead::Coordinate* widths,int factor,float dial,float start,float end)
    {
        const auto fill=[&](auto map) {
            for(int k=0;k<factor;++k)
            {
                const float u=(k+1.f)/factor;
                widths[k]=PulseWidthRead::prepare(map(start*(1.f-u)+end*u));
            }
        };
        const float low=std::floor(start);
        if(low==std::floor(end) && dial==std::floor(dial))
        {
            const float first=ModulationEnvelope::pulseWidthForDial(dial,low);
            const float delta=ModulationEnvelope::pulseWidthForDial(dial,low+1.f)-first;
            fill([&](float v){return first+delta*(v-low);});
        }
        else
            fill([&](float v){return ModulationEnvelope::pulseWidthForDial(dial,v);});
    }

    void OscillatorAudioRenderer::processRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::ModulationRamp* ramp,
        bool movePulse)
    {
        const auto native=sectionInput(oscillator,config,input,lfos,position,bank);
        const PulseWidthRead::Coordinate* widths=nullptr;
        std::array<PulseWidthRead::Coordinate,OversamplingSettings::factors.back()> local;
        if(movePulse)
        {
            if(!config.pulseEnvelope && lfos.pulseWidths && input.pulseControl==0.f)
                widths=lfos.pulseWidths+position*factor;
            else
            {
                const float* projected=config.pulseReceiver ? lfos.pulseEndpoints : nullptr;
                const float base=projected ? input.pulseControl : pulseControl(config,input,lfos,position);
                const float held=config.pulseEnvelope ? input.envelope : 0.f;
                const float dial=fractionalDial(config.pulseWidth);
                const auto control=[&](int edge) {
                    const float pulse=projected ? base+projected[2*position+edge] : base;
                    const float level=config.pulseEnvelope && ramp ? ramp->levelAt(position+edge) : held;
                    return pulse+level;
                };
                const float start=control(0),end=control(1);
                if(ramp && ramp->inDecay(position))
                    preparePulseDecay(local.data(),factor,dial,start,end);
                else
                    PulseWidthRead::prepareRamp(local.data(),factor,
                        ModulationEnvelope::pulseWidthForDial(dial,start),ModulationEnvelope::pulseWidthForDial(dial,end));
                widths=local.data();
            }
        }
        if(!ramp || config.pulseEnvelope)
            return oscillator.processPulseRamp(frame,factor,native,widths);

        const float start=ramp->levelAt(position),end=ramp->levelAt(position+1);
        double pitchSlope=0,depthSlope=0;
        if(config.pitchEnvelope)
        {
            const float basePitch=input.secondPitch+(config.secondTracksKeyboard ? input.glidePitch : 0.f);
            const auto frequency=[&](float level) {
                return ModulationEnvelope::pitchFrequency(input.secondFrequency,
                    config.pitchReceiver ? basePitch+level : level);
            };
            pitchSlope=(frequency(end)-frequency(start))*(double(kPhaseScale27)/oscillator.sampleRate);
        }
        else if(input.fm.depth>0.f && !input.ring && config.fmEnvelopeDial>=0.f)
        {
            float held=0.f;
            if(lfos.available)for(size_t k=0;k<2;++k)
                if(lfos.receivers[k].enabled && lfos.receivers[k].destination==LfoDestination::Fm)
                    held+=lfos.values[k][position];
            const double dial=fractionalDial(config.fmEnvelopeDial);
            const double slope=FrequencyModulation::depth(dial,held+end)-FrequencyModulation::depth(dial,held+start);
            // Anchor the slope to the slewed depth. Avoid negative depths near zero.
            depthSlope=std::clamp(slope,-2.*input.fm.depth,2.*input.fm.depth);
        }
        oscillator.processAttackFrame(frame,factor,native,widths,pitchSlope,depthSlope);
    }
}
