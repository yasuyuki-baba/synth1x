#include "OscillatorAudioRenderer.h"

namespace synth1x::dsp
{
    void OscillatorAudioRenderer::processPulseRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::Attack* attack)
    {
        const auto native=sectionInput(oscillator,config,input,lfos,position,bank);
        if(config.pulseReceiver && !config.pulseEnvelope && lfos.pulseWidths && input.pulseControl==0.f)
            return oscillator.processPulseRamp(frame,factor,native,lfos.pulseWidths+position*factor);
        const float* projected=config.pulseReceiver ? lfos.pulseEndpoints : nullptr;
        const float base=projected ? input.pulseControl : pulseControl(config,input,lfos,position);
        const float held=config.pulseEnvelope ? input.envelope : 0.f;
        const float dial=fractionalDial(config.pulseWidth);
        const auto width=[&](int edge) {
            const float pulse=projected ? base+projected[2*position+edge] : base;
            return ModulationEnvelope::pulseWidthForDial(dial,pulse+(attack ? attack->levelAt(position+edge) : held));
        };
        std::array<PulseWidthRead::Coordinate,OversamplingSettings::factors.back()> widths;
        PulseWidthRead::prepareRamp(widths.data(),factor,width(0),width(1));
        oscillator.processPulseRamp(frame,factor,native,widths.data());
    }
}
