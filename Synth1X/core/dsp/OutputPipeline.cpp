#include "StereoBalance.h"
#include "OutputPipeline.h"

namespace synth1x::dsp
{
    void OutputPipeline::prepareGain(float rate,bool preserve)
    { outputGain.prepare(rate,preserve); }
    void OutputPipeline::prepareProcessors(float rate,bool preserve)
    {
        if(!preserve)audioOversampler.reset();
        // The output balance keeps its 44.1 kHz smoothing clock across host rate changes.
        nativePan.prepare(44100.0f,preserve);
        nativePhaser.prepare(rate,preserve);
        nativeMultiEffect.prepare(rate,preserve);
    }
    void OutputPipeline::prepareEffects(const ::synth1x::audio::ProcessSpec& spec,bool preserveVoices,bool rateChanged)
    {
        if(preserveVoices && rateChanged)equalizer.updateSampleRate(spec.sampleRate);
        else equalizer.prepare(spec);
        if(spec.sampleRate>=10000.0f && spec.sampleRate<=384000.0f)wetEffects.prepare(spec.sampleRate);
        else wetEffects.reset();
    }
    void OutputPipeline::release(bool retainTone)
    {
        if(!retainTone)equalizer.reset();
        wetEffects.reset();
    }
    void OutputPipeline::process(::synth1x::audio::AudioBuffer<float>& buffer,int outputStart,int outputFrames,
        const OutputPipelineSettings& settings,const OutputProcessContext& context,const ReceiverLfoView& panControls)
    {
        const bool useWetEffects=!context.bypassEffects
            && context.sampleRate>=10000.0f && context.sampleRate<=384000.0f;
        bool graphSilent=settings.nativeSilenceGraph && context.inputSilent;
        if(!context.bypassEffects)
            graphSilent=processToneAndEffects(buffer,outputStart,outputFrames,settings,
                context.inputSilent,graphSilent,context.pauseEffectClock);
        processBalance(buffer,outputStart,outputFrames,settings,graphSilent,panControls);
        if(useWetEffects)processWetEffects(buffer,outputStart,outputFrames,settings,graphSilent);
        processGain(buffer,outputStart,outputFrames,context.gainBlockCapacity,
            OutputGain::midiVolumeTarget(context.midiVolume));
    }

    bool OutputPipeline::processToneAndEffects(::synth1x::audio::AudioBuffer<float>& buffer,int outputStart,int outputFrames,
        const OutputPipelineSettings& settings,bool inputSilent,bool graphSilent,bool pauseEffectClock)
    {
        const bool nativeSilenceGraph=settings.nativeSilenceGraph;
        const bool nativeGainSilence=settings.nativeGainSilence;
        nativeMultiEffect.setDials(settings.nativeMultiEffectDials[0],settings.nativeMultiEffectDials[1],settings.nativeMultiEffectDials[2]);
        const bool highRateDrive=audioOversampler.getFactor()>1 && isDistortion(settings.nativeMultiEffectType);
        const bool highRateCompressor=audioOversampler.getFactor()>1 && settings.nativeMultiEffectType==MultiEffectType::Compressor;
        const bool highRateRing=audioOversampler.getFactor()>1 && settings.nativeMultiEffectType==MultiEffectType::RingModulator
            && nativeMultiEffect.canOversampleRing();
        if(highRateRing)nativeMultiEffect.prepareOversampledRing(audioOversampler.getFactor());
        if(audioOversampler.getFactor()>1)
        {
            const auto startingRingPhase=highRateRing && inputSilent ? nativeMultiEffect.ringPhase() : std::array<float,2>{};
            auto* left=buffer.getWritePointer(0,outputStart);
            auto* right=buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr;
            bool nonzero=false;
            // Ring and Compressor produce no output for zero input once the FIRs drain.
            const bool skipSilent=(highRateRing || highRateCompressor) && inputSilent && audioOversampler.linearTailDrained();
            const auto processEffect=[&](float* l,float* r,int count) {
                for(int k=0;k<count;++k){l[k]/=OutputGain::defaultTarget;r[k]/=OutputGain::defaultTarget;}
                nativeMultiEffect.process(settings.nativeMultiEffectType,l,r,count,false);
                for(int k=0;k<count;++k){l[k]*=OutputGain::defaultTarget;r[k]*=OutputGain::defaultTarget;}
            };
            for(int i=0;i<outputFrames && !skipSilent;++i)
            {
                const float inputRight=right ? right[i] : left[i];
                const auto output=highRateDrive ? audioOversampler.process(left[i],inputRight,processEffect)
                    : highRateCompressor ? audioOversampler.processWithoutKernelTail(left[i],inputRight,processEffect)
                    : highRateRing ? audioOversampler.processWithoutKernelTail(left[i],inputRight,[&](float* l,float* r,int count) {
                        nativeMultiEffect.processOversampledRing(l,r,count);
                    }) : audioOversampler.processLinear(left[i],inputRight);
                left[i]=output[0];if(right)right[i]=output[1];
                nonzero=nonzero || output[0]!=0 || output[1]!=0;
            }
            // Render pending FIR tails before deciding if a quiet block advances Ring.
            if(highRateRing && inputSilent && !nonzero)nativeMultiEffect.restoreRingPhase(startingRingPhase);
            if(highRateCompressor && !nonzero && audioOversampler.linearTailDrained())nativeMultiEffect.resetCompressor();
            inputSilent=!nonzero;
            pauseEffectClock=false;
            graphSilent=false; // Prepared FIR/drive tails must drain during idle input.
        }
        if(!highRateDrive && !highRateRing && !highRateCompressor && settings.nativeMultiEffectType!=MultiEffectType::Off)
        {
            // Nonlinear effects consume the native VCA level. The existing
            // voice trim represents the master stage after these devices.
            buffer.applyGain(outputStart,outputFrames,1.0f/OutputGain::defaultTarget);
            const bool effectSilent=nativeMultiEffect.process(settings.nativeMultiEffectType,buffer.getWritePointer(0,outputStart),
                buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr,outputFrames,inputSilent,
                nativeSilenceGraph && pauseEffectClock);
            graphSilent=nativeSilenceGraph && effectSilent;
            buffer.applyGain(outputStart,outputFrames,OutputGain::defaultTarget);
        }
        nativePhaser.setDials(settings.nativePhaserDepth,settings.nativePhaserRate,settings.nativePhaserFeedback,settings.nativePhaserPairs);
        if(settings.nativePhaser)
        {
            graphSilent=nativeSilenceGraph && inputSilent;
            nativePhaser.process(buffer.getWritePointer(0,outputStart),
                buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr,outputFrames,graphSilent);
        }
        if(audioOversampler.getFactor()>1)graphSilent=false;
        equalizer.setParams(settings.eq);
        if(nativeSilenceGraph)equalizer.processNative(buffer.getWritePointer(0,outputStart),
            buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr,outputFrames,graphSilent,
            nativeGainSilence ? OutputGain::defaultTarget*settings.masterVolume : 1.0f);
        else
        {
            ::synth1x::audio::AudioBlock<float> block(buffer);
            auto subBlock=block.getSubBlock(static_cast<std::size_t>(outputStart),static_cast<std::size_t>(outputFrames));
            ::synth1x::audio::ProcessContextReplacing<float> context(subBlock);
            equalizer.process(context);
        }
        return graphSilent;
    }

    void OutputPipeline::processBalance(::synth1x::audio::AudioBuffer<float>& buffer,int outputStart,int outputFrames,
        const OutputPipelineSettings& settings,bool graphSilent,const ReceiverLfoView& panControls)
    {
        if(settings.panLfo && !graphSilent && buffer.getNumChannels() >= 2) {
            const auto controls=[&](int slot) -> const float* {
                return panControls.receivers[slot].enabled && panControls.receivers[slot].destination==LfoDestination::Pan
                    ? panControls.values[slot] : nullptr;
            };
            nativePan.processBlock(buffer.getWritePointer(0,outputStart),buffer.getWritePointer(1,outputStart),
                outputFrames,controls(0),controls(1),settings.pan);
        }
        else if(!settings.panLfo)
        {
            // Ordinary balance follows nonlinear MultiFX and Tone too.
            // Applying it per voice changes quantizer/drive input levels.
            const auto balance=StereoBalance::gains(settings.pan);
            const float left=balance.left,right=balance.right;
            if(buffer.getNumChannels()>=2)
            {
                buffer.applyGain(0,outputStart,outputFrames,left);
                buffer.applyGain(1,outputStart,outputFrames,right);
            }
            else buffer.applyGain(0,outputStart,outputFrames,(left+right)*.5f);
        }
    }

    void OutputPipeline::processWetEffects(::synth1x::audio::AudioBuffer<float>& buffer,int outputStart,int outputFrames,
        const OutputPipelineSettings& settings,bool graphSilent)
    {
        const bool nativeSilenceGraph=settings.nativeSilenceGraph;
        wetEffects.setParams(settings.delay,settings.chorus,settings.hostBpm);
        // Both disabled kernels leave stereo audio alone. Keep their control
        // updates above so enabling either one still starts at the same state.
        if(buffer.getNumChannels()>1 && !settings.delay.enable && !settings.chorus.enabled)return;
        if(nativeSilenceGraph)wetEffects.process(buffer.getWritePointer(0,outputStart),
            buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr,outputFrames,graphSilent);
        else wetEffects.process(buffer.getWritePointer(0,outputStart),
            buffer.getNumChannels()>1 ? buffer.getWritePointer(1,outputStart) : nullptr,outputFrames);
    }

    void OutputPipeline::processGain(::synth1x::audio::AudioBuffer<float>& buffer,int outputStart,int outputFrames,int capacity,float target)
    {
        // The voice trim already includes the default master target. Apply the
        // smoothed MIDI target relative to that gain after effects.
        for (int offset = 0; offset < outputFrames;)
        {
            if (buffer.getNumChannels() >= 2 && outputGain.value() == target)
            {
                if (target != OutputGain::defaultTarget)
                {
                    const float gain = target / OutputGain::defaultTarget;
                    buffer.applyGain (0, outputStart + offset, outputFrames - offset, gain);
                    buffer.applyGain (1, outputStart + offset, outputFrames - offset, gain);
                }
                return;
            }
            const int size = std::min ({capacity, 256, outputFrames - offset});
            for (int i = 0; i < size; ++i)
            {
                const float left = outputGain.next (target) / OutputGain::defaultTarget;
                const float right = outputGain.next (target) / OutputGain::defaultTarget;
                const int frame = outputStart + offset + i;
                if (buffer.getNumChannels() >= 2)
                {
                    buffer.setSample (0, frame, buffer.getSample (0, frame) * left);
                    buffer.setSample (1, frame, buffer.getSample (1, frame) * right);
                }
                else if (buffer.getNumChannels() == 1)
                    buffer.setSample (0, frame, buffer.getSample (0, frame) * (left + right) * 0.5f);
            }
            outputGain.finish (target);
            offset += size;
        }
    }

}
