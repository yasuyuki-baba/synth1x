#include "OscillatorAudioRenderer.h"
#include "FrequencyModulation.h"

namespace synth1x::dsp
{
    // Interpolate the combined modulation before mapping it to pulse width.
    // A frame inside one knot interval can reuse the two mapped widths.
    static void preparePulseDecay(PulseWidthRead::Coordinate* widths,int factor,float dial,float start,float end)
    {
        const float inverse=1.f/factor;
        const auto fill=[&](auto map) {
            for(int k=0;k<factor;++k)
            {
                const float u=(k+1.f)*inverse;
                widths[k]=PulseWidthRead::prepare(map(start*(1.f-u)+end*u));
            }
        };
        const float low=std::floor(start);
        if(low==std::floor(end) && dial==std::floor(dial))
        {
            const float base=dial*(1.f/127.f);
            const int knot=static_cast<int>(low);
            const float first=ModulationEnvelope::pulseWidthBins(base,knot);
            const float delta=ModulationEnvelope::pulseWidthBins(base,knot+1)-first;
            fill([&](float v){return first+delta*(v-low);});
        }
        else
            fill([&](float v){return ModulationEnvelope::pulseWidthForDial(dial,v);});
    }

    static void preparePulseFrame(OscillatorAudioRenderer::PulseFrame& frame,int position,int factor,
        float dial,float base,const float* projected,float held,const FilterEnvelope::ModulationRamp* ramp)
    {
        const auto pulse=[&](int edge) {
            return projected ? base+projected[2*position+edge] : base;
        };
        float start=held,end=held;
        if(ramp)
        {
            start=position>0 && frame.position==position-1 ? frame.lastLevel : ramp->levelAt(position);
            end=ramp->levelAt(position+1);
            frame.lastLevel=end;
        }
        start=pulse(0)+start;
        end=pulse(1)+end;
        if(ramp && ramp->inDecay(position))
            preparePulseDecay(frame.widths.data(),factor,dial,start,end);
        else
            PulseWidthRead::prepareRamp(frame.widths.data(),factor,
                ModulationEnvelope::pulseWidthForDial(dial,start),ModulationEnvelope::pulseWidthForDial(dial,end));
        frame.position=position;
    }

    void OscillatorAudioRenderer::processRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::ModulationRamp* ramp,
        bool movePulse,PulseFrame* shared)
    {
        const auto native=sectionInput(oscillator,config,input,lfos,position,bank);
        const PulseWidthRead::Coordinate* widths=nullptr;
        PulseFrame local;
        if(movePulse)
        {
            if(!config.pulseEnvelope && lfos.pulseWidths && input.pulseControl==0.f)
                widths=lfos.pulseWidths+position*factor;
            else
            {
                // Only the projected envelope is common. The held input and
                // the FM drive still belong to each individual oscillator.
                const auto* envelope=config.pulseEnvelope ? ramp : nullptr;
                auto& pulse=shared && envelope && input.pulseControl==0.f ? *shared : local;
                if(pulse.position!=position)
                {
                    const float* projected=config.pulseReceiver ? lfos.pulseEndpoints : nullptr;
                    const float base=projected ? input.pulseControl : pulseControl(config,input,lfos,position);
                    preparePulseFrame(pulse,position,factor,fractionalDial(config.pulseWidth),base,
                        projected,config.pulseEnvelope ? input.envelope : 0.f,envelope);
                }
                widths=pulse.widths.data();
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
