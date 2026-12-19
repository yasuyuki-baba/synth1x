#include "SynthVoiceRender.h"

#if SYNTH1X_DIODE_PAIR
namespace synth1x
{
    void SynthVoice::renderOrDeferFilter(audio::AudioBuffer<float>& output,int start,int count,
                                         DeferredFilter& pending,DeferredFilter& next)
    {
        if(audioFactor!=1 || offline::bypassEnvelopes() || offline::bypassFilter())
        {
            finishDeferredFilters(output,start,count,pending);
            renderNextBlock(output,start,count);
            return;
        }
        renderBlock<FilterRender::DeferredNote>(output,start,count,&pending,&next);
    }

    void SynthVoice::finishDeferredFilters(audio::AudioBuffer<float>& output,int start,int count,
                                           DeferredFilter& first,DeferredFilter* second)
    {
        if(!first.voice)return;
        if(second)
            first.core->filter.renderPair(second->core->filter,first.samples.data(),second->samples.data(),
                                          count,first.cutoff.data(),second->cutoff.data());

        auto* const leftOutput=output.getWritePointer(0,start);
        auto* const rightOutput=output.getNumChannels()>=2 ? output.getWritePointer(1,start) : nullptr;
        const auto mix=[&]<bool filtered>(DeferredFilter& span) {
            for(int i=0;i<count;++i)
            {
                float sample=span.samples[i];
                if constexpr(!filtered)
                    sample=span.core->filter.processNativeIndex(sample,span.cutoff[i]);
                float left,right;
                span.voice->amplifier.processSample(sample*span.amplitude[i],1.0f,span.balance,left,right);
                // Match the scalar voice's accumulation into a zero-initialized sum.
                left=(0.0f+left)*span.gain;
                right=(0.0f+right)*span.gain;
                if(rightOutput)
                {
                    leftOutput[i]+=left;
                    rightOutput[i]+=right;
                }
                else
                    leftOutput[i]+=(left+right)*0.5f;
            }
            span.voice->finishVoiceSpan({true},false);
            span.voice=nullptr;
        };
        if(second)
        {
            mix.template operator()<true>(first);
            mix.template operator()<true>(*second);
        }
        else
            mix.template operator()<false>(first);
    }

    void SynthVoice::renderPairedFilterBlock(audio::AudioBuffer<float>& outputBuffer,int startSample,int numSamples)
    {
        if(audioFactor>1 && (activeCoreCount()<2 || offline::bypassEnvelopes() || offline::bypassFilter()))
        {
            renderNextBlock(outputBuffer,startSample,numSamples);
            return;
        }
        renderBlock<FilterRender::PairedCores>(outputBuffer,startSample,numSamples);
    }
}
#endif
