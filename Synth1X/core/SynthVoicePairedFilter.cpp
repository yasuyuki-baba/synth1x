#include "SynthVoiceRender.h"

#if SYNTH1X_DIODE_PAIR
namespace synth1x
{
    void SynthVoice::renderOrDeferFilter(audio::AudioBuffer<float>& output,int start,int count,
                                         DeferredFilter& pending,DeferredFilter& next)
    {
        if((pending.voice && pending.voice->audioFactor!=audioFactor) || offline::bypassEnvelopes() || offline::bypassFilter())
        {
            finishDeferredFilters(output,start,count,pending);
            renderNextBlock(output,start,count);
            return;
        }
        renderBlock<FilterRender::DeferredNote>(output,start,count,&pending,&next);
    }

    void SynthVoice::DeferredFilter::mixOversampledFrame(int frame,int start)
    {
        const int factor=voice->audioFactor;
        const int offset=(start+frame-voice->audioChunkStart)*factor;
        for(int step=0;step<factor;++step)
        {
            const float sample=highRate[frame*factor+step];
            float left,right;
            voice->amplifier.processSample(sample*amplitude[frame],1.f,balance,left,right);
            voice->audioLeft[offset+step]+=(0.f+left)*gain;
            voice->audioRight[offset+step]+=(0.f+right)*gain;
        }
    }

    void SynthVoice::DeferredFilter::finish()
    {
        voice->finishVoiceSpan({true},false);
        voice=nullptr;
    }

    void SynthVoice::finishDeferredFilters(audio::AudioBuffer<float>& output,int start,int count,
                                           DeferredFilter& first,DeferredFilter* second)
    {
        if(!first.voice)return;
        if(first.voice->audioFactor>1)
        {
            // A partner can become unavailable after a change in the Unison layout.
            const int factor=first.voice->audioFactor;
            for(int i=0;i<count;++i)
            {
                auto* frame=first.highRate+i*factor;
                for(int j=0;j<factor;++j)
                    frame[j]=first.core->filter.processNativeIndex(frame[j],first.cutoff[i]);
                first.mixOversampledFrame(i,start);
            }
            first.finish();
            return;
        }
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
            span.finish();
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
