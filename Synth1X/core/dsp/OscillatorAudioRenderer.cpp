#include "OscillatorAudioRenderer.h"

namespace synth1x::dsp
{
    void OscillatorAudioRenderer::processPulseAttack(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::Attack& attack)
    {
        const auto native=sectionInput(oscillator,config,input,lfos,position,bank);
        const auto base=pulseControl(config,input,lfos,position);
        const auto dial=fractionalDial(config.pulseWidth);
        const float start=ModulationEnvelope::pulseWidthForDial(dial,base+attack.levelAt(position));
        const float end=ModulationEnvelope::pulseWidthForDial(dial,base+attack.levelAt(position+1));
        oscillator.processAttack(frame,factor,native,start,end);
    }
}
