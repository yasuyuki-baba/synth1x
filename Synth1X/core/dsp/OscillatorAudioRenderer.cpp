#include "OscillatorAudioRenderer.h"
#include "FrequencyModulation.h"

namespace synth1x::dsp
{
    void OscillatorAudioRenderer::processRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::Attack* attack,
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
                const auto width=[&](int edge) {
                    const float pulse=projected ? base+projected[2*position+edge] : base;
                    const float level=config.pulseEnvelope && attack ? attack->levelAt(position+edge) : held;
                    return ModulationEnvelope::pulseWidthForDial(dial,pulse+level);
                };
                PulseWidthRead::prepareRamp(local.data(),factor,width(0),width(1));
                widths=local.data();
            }
        }
        if(!attack || config.pulseEnvelope)
            return oscillator.processPulseRamp(frame,factor,native,widths);

        const float start=attack->levelAt(position),end=attack->levelAt(position+1);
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
