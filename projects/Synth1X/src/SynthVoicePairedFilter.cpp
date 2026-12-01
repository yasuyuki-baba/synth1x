#include "SynthVoiceRender.h"

#if SYNTH1X_DIODE_PAIR
namespace synth1x
{
    void SynthVoice::renderPairedFilterBlock(audio::AudioBuffer<float>& outputBuffer,int startSample,int numSamples)
    {
        renderBlock<true>(outputBuffer,startSample,numSamples);
    }
}
#endif
