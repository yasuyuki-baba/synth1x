#pragma once
#include "offline/RenderDiagnostics.h"
#include "dsp/Unison.h"
#include "SynthVoice.h"
#include "VoiceCorePool.h"
#include "render/VoiceConfiguration.h"
#include "render/VoiceAudioConfiguration.h"
#include "render/VoiceTuningConfiguration.h"
#include "render/VoiceLifecycleConfiguration.h"
#include "dsp/AmplitudeBlockRenderer.h"
#include "dsp/FractionalDial.h"
#include "dsp/FrequencyModulation.h"
#include "dsp/OscillatorTuning.h"
#include <cmath>
#include <cstring>


namespace synth1x
{
    inline int SynthVoice::mapWave(float norm) noexcept
    {
        if (norm > 1.0f) return 4; // Noise
        if (norm <= 0.25f) return 0; // Saw
        if (norm <= 0.50f) return 1; // Square
        if (norm <= 0.75f) return 2; // Tri
        return 3; // Sine
    }

    // One bounded workspace per render call. Only active cores write their buffers.
    struct SynthVoice::RenderSpan
    {
        SynthVoice& voice;
        const RenderControls& params;
        audio::AudioBuffer<float>& outputBuffer;
        const int startSample,numSamples,audioFactor,bend;
        const bool bypassEnv,syncEnabled,ringEnabled;
        bool projectCutoff {};
        const std::array<bool,8>& renderCore;
        const dsp::ReceiverLfoView lfoView;
        const dsp::OscillatorAudioSettings oscillatorAudio;
        const dsp::FilterAudioSettings filterAudio;
        const dsp::VoiceTuning tuning;
        int gainOffset;
        float overallGain;
        std::array<bool,8> fixedSpan{};
        std::array<dsp::VoiceControlBuffer,8> coarsePitch;
        std::array<dsp::VoiceControlBuffer,8> glidePitch,envelopeOrAudio,cutoffIndices;
        std::array<dsp::FmControlBuffer,8> fmControls;
        std::array<dsp::OscillatorControlRenderer::FmSpan,8> fmSpans;
        alignas(16) std::array<std::array<float,260>,8> amplitudeGains;
        std::array<dsp::VoiceControlBuffer,8> gainIncrements;
        std::array<dsp::VoiceTuning::Core,8> coreTuning;
        std::array<dsp::StereoBalance,8> coreBalances;
        std::array<dsp::VoiceSpanBuffer,8> envelopeRemaining;
        std::array<dsp::FilterEnvelope::ModulationRamp,8> modRamps;
        std::array<dsp::VoiceControlBuffer,8> cutoffStarts;

        bool projectModulation {},shareModulation {};
        void captureModulation()
        {
            if(audioFactor==1)return;
            projectModulation=oscillatorAudio.pulseEnvelope ||
                (mapWave(params.osc2WaveIndex)!=4 && (oscillatorAudio.pitchEnvelope ||
                 (oscillatorAudio.fmEnvelopeDial>=0.f && !ringEnabled)));
            if(!projectModulation)return;
            shareModulation=oscillatorAudio.pulseEnvelope || voice.activeCoreCount()>1;
            const dsp::FilterEnvelope::ModulationRamp* first=nullptr;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                auto& ramp=modRamps[v];
                ramp=voice.cores[v]->modulationEnvelope.modulationRamp();
                if(!first)first=&ramp;
                else if(shareModulation && *first!=ramp)shareModulation=false;
            }
        }

        RenderSpan(SynthVoice& owner,audio::AudioBuffer<float>& output,int start,int count,
                   const std::array<bool,8>& active,bool bypass)
            : voice(owner),params(owner.params),outputBuffer(output),
              startSample(start),numSamples(count),audioFactor(owner.audioFactor),bend(owner.pitchBendOffset),
              bypassEnv(bypass),syncEnabled(params.osc2Sync>0),ringEnabled(params.ringMod>0),renderCore(active),
              lfoView(render::receiverLfos(owner.globalLfoBlock,start,params.lfo1,params.lfo2)),
              oscillatorAudio(render::oscillatorAudio(params,bypass,bend!=0)),
              filterAudio(render::filterAudio(params,bypass)),
              tuning(render::voiceTuning(params,bypass),owner.midiNote)
        {}

        void renderControls()
        {
            const auto oscillatorControl=render::oscillatorControls(params,voice.sampleRate,bypassEnv);
            const auto filterControl=render::filterControls(params,bypassEnv);
            // Preserve the native stage order across all cores. Child controllers
            // retain separate oscillator-envelope/glide/FM and filter partitions.
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
                dsp::OscillatorControlRenderer::envelope(oscillatorControl,lfoView,voice.cores[v]->modulationEnvelope,
                    numSamples,envelopeOrAudio[v],envelopeRemaining[v]);
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
                dsp::OscillatorControlRenderer::glide(oscillatorControl,lfoView,voice.cores[v]->portamento,
                    numSamples,envelopeRemaining[v],glidePitch[v],audioFactor>1);
            dsp::OscillatorControlRenderer::FmTargets targets;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
                fmSpans[v]=dsp::OscillatorControlRenderer::fm(oscillatorControl,lfoView,voice.cores[v]->fm,
                    numSamples,envelopeOrAudio[v],envelopeRemaining[v],fmControls[v],
                    &voice.cores[v]->coarse,&coarsePitch[v],
                    projectModulation && oscillatorControl.envelopeFm ? &modRamps[v] : nullptr,
                    shareModulation && oscillatorControl.envelopeFm ? &targets : nullptr);
            const auto* block=voice.globalLfoBlock;
            projectCutoff=audioFactor>1 && filterControl.enabled;
            const auto* endpoints=projectCutoff && filterControl.filterLfo && block && block->filterProjectionActive
                ? block->filterEndpoints.data()+2*(startSample-block->startSample) : nullptr;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                auto& core=*voice.cores[v];
                if(projectCutoff)
                    dsp::FilterControlRenderer::renderProjected(filterControl,lfoView,core.filterEnvelope,core.cutoff,
                        core.keyboardOffset,core.unisonOffset,numSamples,cutoffIndices[v],cutoffStarts[v],endpoints);
                else
                    dsp::FilterControlRenderer::render(filterControl,lfoView,core.filterEnvelope,core.cutoff,
                        core.keyboardOffset,core.unisonOffset,numSamples,cutoffIndices[v]);
            }
        }

        dsp::Filter::Cutoff cutoffAt(int slot,int frame) const noexcept
        {
            return {cutoffIndices[slot][frame],projectCutoff ? cutoffStarts[slot][frame] : -1.f};
        }

        void renderAmplitude()
        {
            // Native oscillator input is rendered for the entire callback before
            // the integer amplitude stage retires the voice. Keep those phase ticks.
            // The native workspace advances by two words per frame. Retain this
            // scheduling coordinate independently of Float32 gain/audio storage.
            gainOffset=!bypassEnv ? (((startSample-voice.nativeWorkspaceOrigin)*2)&3) : 0;
            if (!bypassEnv)
                for (int v = 0; v < voice.activeCoreCount(); ++v) if (renderCore[v])
                {
                    const auto dispatch=dsp::AmplitudeBlockRenderer::render(
                        {gainOffset},lfoView,
                        voice.cores[v]->amplitude,numSamples,amplitudeGains[v].data(),
                        audioFactor>1 ? gainIncrements[v].data() : nullptr,audioFactor);
                    voice.renderedSignal=voice.renderedSignal || dispatch.signalDispatched;
                    voice.effectClockActive=voice.effectClockActive || dispatch.advanceEffectClock;
                }
            const float velocityGain = dsp::AmplitudeEnvelope::velocityForDials(
                static_cast<int>(std::lround(voice.level*127)),dsp::fractionalDial(params.ampVelocity));
            const float sy1AmpGain = dsp::AmplitudeEnvelope::gainForDial(dsp::fractionalDial(params.ampGainMultiplier));
            overallGain=bypassEnv ? sy1AmpGain*params.masterVolume*velocityGain : params.masterVolume;
        }

        void configureCores()
        {
            for (auto* core : voice.cores) if (core != nullptr) core->phase.setDial (params.oscillatorPhaseDial);
            const int numUnison=tuning.unisonCount();
            const auto& unison=tuning.unison;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                coreTuning[v]=tuning.prepareCore(unison.pitchCents[voice.layoutSlot(v)]);
                const float pan=dsp::Unison::panOffset(numUnison,voice.layoutSlot(v),params.unisonPan);
                coreBalances[v]=dsp::StereoBalance::gains(pan);
                dsp::FilterAudioRenderer::configure(voice.cores[v]->filter,filterAudio);
            }

            for (int v = 0; v < voice.activeCoreCount(); ++v) {
                if (voice.cores[v] == nullptr) continue;
                // Per-voice parameter caching
                voice.cores[v]->oscillator.params.osc1Wave = mapWave(params.osc1WaveIndex);
                voice.cores[v]->oscillator.stackDial = params.osc1StackDial;
                voice.cores[v]->oscillator.params.osc2Wave = mapWave(params.osc2WaveIndex);
            }
        }

        void stageOscillators()
        {
            if(audioFactor!=1)return;
            // FM has consumed this envelope. Staged oscillators read each run's
            // remaining envelope input before reusing its storage for audio.
            auto& oscillatorSamples=envelopeOrAudio;
            const bool usesOscillatorEnvelope=oscillatorAudio.pitchEnvelope || oscillatorAudio.pulseEnvelope;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                auto& core=*voice.cores[v];
                if(!fmSpans[v].coarseAtTarget)continue;
                using RenderPath=dsp::OscillatorSection::RenderPath;
                const auto path=core.oscillator.selectRenderPath(voice.waveTableBankPtr,syncEnabled,ringEnabled,fmSpans[v].hasFm);
                if(path==RenderPath::frame)continue;
                const auto input=baseOscillatorInput(coreTuning[v]);
                dsp::OscillatorAudioRenderer::renderFixedRuns(core.oscillator,oscillatorAudio,input,lfoView,
                    glidePitch[v],bend,voice.waveTableBankPtr,oscillatorSamples[v].data(),numSamples,
                    path==RenderPath::coupledRun ? fmControls[v].data() : nullptr,
                    usesOscillatorEnvelope ? envelopeOrAudio[v].data() : nullptr,envelopeRemaining[v].data());
                fixedSpan[v]=true;
            }
        }

        void writeFrame(int frame,float left,float right)
        {
            if (outputBuffer.getNumChannels()>=2)
            {
                outputBuffer.addSample(0,startSample+frame,left);
                outputBuffer.addSample(1,startSample+frame,right);
            }
            else
                outputBuffer.addSample(0,startSample+frame,(left+right)*0.5f);
        }

#if SYNTH1X_DIODE_PAIR
        bool stageDeferredNote(DeferredFilter& pending,DeferredFilter& deferred)
        {
            if(voice.activeCoreCount()!=1 || !renderCore[0] || (audioFactor==1 && !fixedSpan[0]))
                voice.finishDeferredFilters(outputBuffer,startSample,numSamples,pending);
            else if(audioFactor==1 || !pending.voice)
            {
                deferred.voice=&voice;
                deferred.core=voice.cores[0];
                deferred.balance=coreBalances[0];
                deferred.gain=params.masterVolume;
                std::copy_n(cutoffIndices[0].data(),numSamples,deferred.cutoff.data());
                std::copy_n(amplitudeGains[0].data()+gainOffset,numSamples,deferred.amplitude.data());
                if(audioFactor==1)
                {
                    std::copy_n(envelopeOrAudio[0].data(),numSamples,deferred.samples.data());
                    return true;
                }
                // Oversampled oscillators use highRate, leaving the native sample buffer free.
                std::copy_n(gainIncrements[0].data(),numSamples,deferred.gainIncrements.data());
                if(projectCutoff)std::copy_n(cutoffStarts[0].data(),numSamples,deferred.samples.data());
                else std::fill_n(deferred.samples.data(),numSamples,-1.f);
            }
            return false;
        }

        bool mixPairedCores()
        {
            if(audioFactor!=1 || numSamples<=0 || filterAudio.bypass || offline::bypassFilter() ||
               !dsp::Filter::supportsPairedMode(filterAudio.type) || voice.activeCoreCount()<2)
                return false;

            std::array<int,8> filterSlots;
            int filterCount=0;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                if(!fixedSpan[v])return false;
                filterSlots[filterCount++]=v;
            }
            if(filterCount<2)return false;

            auto& oscillatorSamples=envelopeOrAudio;
            int i=0;
            for(;i+1<filterCount;i+=2)
            {
                const int a=filterSlots[i],b=filterSlots[i+1];
                const auto& firstCutoff=cutoffIndices[a];
                const auto& secondCutoff=cutoffIndices[b];
                voice.cores[a]->filter.renderPair(voice.cores[b]->filter,
                    oscillatorSamples[a].data(),oscillatorSamples[b].data(),
                    numSamples,firstCutoff.data(),secondCutoff.data());
            }
            if(i<filterCount)
            {
                const int v=filterSlots[i];
                auto& buffer=oscillatorSamples[v];
                for(int j=0;j<numSamples;++j)
                    buffer[j]=dsp::FilterAudioRenderer::process(voice.cores[v]->filter,filterAudio,
                        {buffer[j],cutoffIndices[v][j]});
            }
            // Keep the core addition order, with independent frames in the inner loop.
            dsp::VoiceControlBuffer combinedL{},combinedR{};
            for(int slot=0;slot<filterCount;++slot)
            {
                const int v=filterSlots[slot];
                for(int frame=0;frame<numSamples;++frame)
                {
                    float sample=oscillatorSamples[v][frame];
                    if(!bypassEnv)sample*=amplitudeGains[v][static_cast<size_t>(frame+gainOffset)];
                    float left,right;
                    voice.amplifier.processSample(sample,1.0f,coreBalances[v],left,right);
                    combinedL[frame]+=left;
                    combinedR[frame]+=right;
                }
            }
            for(int frame=0;frame<numSamples;++frame)
                writeFrame(frame,combinedL[frame]*overallGain,combinedR[frame]*overallGain);
            return true;
        }
#endif

        // When coarse pitch is moving, reuse the last frequency within this span.
        std::array<float,8> coarseFrequencies;
        dsp::OscillatorAudioInput baseOscillatorInput(const dsp::VoiceTuning::Core& frequency) const noexcept
        {
            return {
                .firstFrequency=frequency.first,.secondFrequency=frequency.second,
                .pulseWidth=params.pulseWidth,.mix=params.oscMix,.subGain=params.subOscGain,
                .sync=syncEnabled,.ring=ringEnabled
            };
        }

        dsp::OscillatorAudioInput oscillatorInput(int v,int frame,const std::array<float,2>& pitch)
        {
            auto frequency=coreTuning[v];
            const auto& coarse=coarsePitch[v];
            if(coarse[frame]!=voice.cores[v]->coarse.target)
            {
                if(frame==0 || coarse[frame]!=coarse[frame-1])
                    coarseFrequencies[v]=tuning.coarseSecond(frequency,coarse[frame],
                        tuning.unison.pitchCents[voice.layoutSlot(v)]);
                frequency.second=coarseFrequencies[v];
            }
            auto input=baseOscillatorInput(frequency);
            input.firstPitch=pitch[0]+bend;
            input.secondPitch=pitch[1]+bend;
            input.glidePitch=glidePitch[v][frame];
            input.envelope=envelopeOrAudio[v][frame];
            input.fm=fmControls[v][frame];
            return input;
        }

        void renderNativeFrame(int i,const std::array<float,2>& pitch)
        {
            float combinedL=0.0f,combinedR=0.0f;
            for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
            {
                auto& core=*voice.cores[v];
                const float signal=fixedSpan[v] ? envelopeOrAudio[v][i]
                    : dsp::OscillatorAudioRenderer::process(core.oscillator,oscillatorAudio,
                        oscillatorInput(v,i,pitch),lfoView,i,voice.waveTableBankPtr);
                float sample=dsp::FilterAudioRenderer::process(core.filter,filterAudio,
                    {signal,cutoffIndices[v][i]});
                if(!bypassEnv)sample*=amplitudeGains[v][i+gainOffset];
                float left,right;
                voice.amplifier.processSample(sample,1.0f,coreBalances[v],left,right);
                combinedL+=left;
                combinedR+=right;
            }
            // Keep the resonant voice's floating-point headroom until the output stage.
            writeFrame(i,combinedL*overallGain,combinedR*overallGain);
        }

        template<FilterRender filterRender>
        void renderFrames(
#if SYNTH1X_DIODE_PAIR
            DeferredFilter* pending,DeferredFilter* deferred
#endif
        )
        {
            if(audioFactor==1)
            {
                for(int i=0;i<numSamples;++i)
                    renderNativeFrame(i,dsp::OscillatorAudioRenderer::pitchAt(lfoView,i));
                return;
            }

            const int factor=audioFactor;
            dsp::OscillatorAudioRenderer::ModulationFrame modulation;
            auto* const shared=shareModulation ? &modulation : nullptr;
            for(int i=0;i<numSamples;++i)
            {
                const auto pitch=dsp::OscillatorAudioRenderer::pitchAt(lfoView,i);
#if SYNTH1X_DIODE_PAIR
                if constexpr(filterRender==FilterRender::DeferredNote)
                    if(deferred->voice)
                    {
                        dsp::OscillatorAudioRenderer::process(voice.cores[0]->oscillator,
                            oscillatorAudio,oscillatorInput(0,i,pitch),lfoView,i,voice.waveTableBankPtr,
                            deferred->highRate+i*factor,factor,projectModulation ? &modRamps[0] : nullptr,shared);
                        continue;
                    }
#endif
                std::array<float,16> highLeft,highRight;
                std::fill_n(highLeft.data(),factor,0.0f);
                std::fill_n(highRight.data(),factor,0.0f);
                for(int v=0;v<voice.activeCoreCount();++v)if(renderCore[v])
                {
                    const auto render=[&](int slot,float* samples) {
                        dsp::OscillatorAudioRenderer::process(voice.cores[slot]->oscillator,
                            oscillatorAudio,oscillatorInput(slot,i,pitch),lfoView,i,voice.waveTableBankPtr,
                            samples,factor,projectModulation ? &modRamps[slot] : nullptr,shared);
                    };
                    const auto mix=[&](int slot,const float* samples) {
                        const float gain=bypassEnv ? 1.f : amplitudeGains[slot][static_cast<size_t>(i+gainOffset)];
                        const float increment=bypassEnv ? 0.f : gainIncrements[slot][i];
                        for(int step=0;step<factor;++step)
                        {
                            float left,right;
                            voice.amplifier.processSample(samples[step]*(gain+step*increment),1.f,coreBalances[slot],left,right);
                            highLeft[step]+=left;highRight[step]+=right;
                        }
                    };
                    std::array<float,16> first;
                    render(v,first.data());
#if SYNTH1X_DIODE_PAIR
                    if constexpr(filterRender==FilterRender::DeferredNote)
                    {
                        if(pending->voice)
                        {
                            pending->core->filter.renderOversampledPair(voice.cores[v]->filter,pending->highRate+i*factor,
                                first.data(),factor,pending->cutoffAt(i),cutoffAt(v,i));
                            // Accumulate each note separately to preserve the output rounding order.
                            pending->mixOversampledFrame(i,startSample);
                            mix(v,first.data());
                            continue;
                        }
                    }
                    if constexpr(filterRender==FilterRender::PairedCores)
                    {
                        // Filter adjacent active cores together and sum them in voice order.
                        if(v+1<voice.activeCoreCount() && renderCore[v+1])
                        {
                            std::array<float,16> second;
                            render(v+1,second.data());
                            voice.cores[v]->filter.renderOversampledPair(voice.cores[v+1]->filter,first.data(),second.data(),factor,
                                cutoffAt(v,i),cutoffAt(v+1,i));
                            mix(v,first.data());
                            mix(v+1,second.data());
                            ++v;
                            continue;
                        }
                    }
#endif
                    if(!filterAudio.bypass)
                        voice.cores[v]->filter.renderOversampled(first.data(),factor,cutoffAt(v,i));
                    mix(v,first.data());
                }
                const int offset=(startSample+i-voice.audioChunkStart)*factor;
                for(int step=0;step<factor;++step)
                {
                    voice.audioLeft[offset+step]+=highLeft[step]*overallGain;
                    voice.audioRight[offset+step]+=highRight[step]*overallGain;
                }
            }
        }
    };

    template<SynthVoice::FilterRender filterRender>
#if defined(_MSC_VER)
    __forceinline
#elif defined(__GNUC__) || defined(__clang__)
    __attribute__((always_inline)) inline
#endif
    void SynthVoice::renderBlock (::synth1x::audio::AudioBuffer<float>& outputBuffer,
                                       int startSample,
                                       int numSamples
#if SYNTH1X_DIODE_PAIR
                                       ,DeferredFilter* pending,DeferredFilter* deferred
#endif
                                       )
    {
        if (sampleRate <= 0.0f || lifecycle.phase()==dsp::VoiceLifecycle::Phase::Idle) return;
        if (numSamples > 256)
        {
            for (int offset = 0; offset < numSamples; offset += 256)
            {
                const int frames=std::min(256,numSamples-offset);
#if SYNTH1X_DIODE_PAIR
                if constexpr(filterRender==FilterRender::PairedCores)
                    renderPairedFilterBlock(outputBuffer,startSample+offset,frames);
                else
#endif
                    renderNextBlock(outputBuffer,startSample+offset,frames);
            }
            return;
        }
        // Snapshot physical activity before VCA advancement. A core finishing
        // its release still renders this complete span; an already idle core
        // keeps its oscillator, filter and receiver history until reuse.
        // Logical note activity and requested Unison layout remain separate.
        const bool bypassEnv = offline::bypassEnvelopes();
        bool amplitudeActive = false;
        // Mono and Legato keep the requested Unison layout and its state.
        // Polyphony limits which of those physical cores advance this span.
        const int renderCount = params.playMode != 0 ? std::min(activeCoreCount(), params.polyphony) : activeCoreCount();
        std::array<bool,8> renderCore {};
        for(int v=0;v<activeCoreCount();++v)if(cores[v]!=nullptr)
        {
            const bool active=cores[v]->amplitude.isActive();
            amplitudeActive=amplitudeActive || active;
            renderCore[v]=v<renderCount && (bypassEnv || active);
        }
        if (!bypassEnv && !amplitudeActive)
        {
            retireNote();
            return;
        }

        updateEnvelopeConfiguration();

        if(bypassEnv)renderedSignal=effectClockActive=true;

        RenderSpan span(*this,outputBuffer,startSample,numSamples,renderCore,bypassEnv);
        span.captureModulation();
        span.renderControls();
        span.renderAmplitude();
        span.configureCores();
        span.stageOscillators();

#if SYNTH1X_DIODE_PAIR
        if constexpr(filterRender==FilterRender::DeferredNote)
            if(span.stageDeferredNote(*pending,*deferred))return;

        if constexpr(filterRender==FilterRender::PairedCores)
        {
            if(!span.mixPairedCores())span.renderFrames<filterRender>(pending,deferred);
        }
        else span.renderFrames<filterRender>(pending,deferred);

        if constexpr(filterRender==FilterRender::DeferredNote)
        {
            if(deferred->voice)return;
            if(pending->voice)pending->finish();
        }
#else
        span.renderFrames<filterRender>();
#endif
        finishVoiceSpan(renderCore,bypassEnv);
    }

    inline void SynthVoice::finishVoiceSpan(const std::array<bool,8>& renderCore,bool bypassEnv)
    {
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])cores[v]->filter.finishNativeBlock();
        if (!bypassEnv)
        {
            const int count = activeCoreCount();
            const bool finished=std::all_of(cores.begin(),cores.begin()+count,
                [](auto* core) {return core==nullptr || !core->amplitude.isActive();});
            for(int v=0;v<count;++v)if(renderCore[v] && !cores[v]->amplitude.isActive())
            {
                // Native VCO envelope history survives stealing while sounding,
                // but the VCA's completed tail resets it before idle reuse.
                cores[v]->fm.settle=true; // CVca end37f00 invokes CVco idle marker3dfd0.
                cores[v]->modulationEnvelope.reset();
                if(params.resetIdleFilter)
                {
                    cores[v]->filterEnvelope.reset();
                    cores[v]->cutoff.settle();
                }
                pool.release(*this,*cores[v]);
                // A surviving logical note must not keep a writable view of a
                // freed lane that another note can claim. Retired whole notes
                // retain their read-only inspection views as before.
                if(!finished)cores[v]=nullptr;
            }
            if(finished)retireNote();
        }

    }
}
