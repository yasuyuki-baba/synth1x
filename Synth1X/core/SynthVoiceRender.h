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

        const auto lfoView=render::receiverLfos(globalLfoBlock,startSample,params.lfo1,params.lfo2);
        const auto oscillatorControl=render::oscillatorControls(params,sampleRate,bypassEnv);
        const auto filterControl=render::filterControls(params,bypassEnv);
        const int bend=pitchBendOffset;
        const auto oscillatorAudio=render::oscillatorAudio(params,bypassEnv,bend!=0);
        const auto filterAudio=render::filterAudio(params,bypassEnv);
        std::array<std::array<float,256>,8> nativeCoarsePitch;
        std::array<dsp::VoiceControlBuffer,8> nativeGlidePitch,nativeModPitch,nativeCutoffIndices;
        std::array<dsp::FmControlBuffer,8> nativeFm;
        std::array<dsp::OscillatorControlRenderer::FmSpan,8> fmSpans;
        std::array<dsp::VoiceSpanBuffer,8> nativeModRemaining;
        // Preserve the native stage order across all cores. Child controllers
        // retain separate oscillator-envelope/glide/FM and filter partitions.
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
            dsp::OscillatorControlRenderer::envelope(oscillatorControl,lfoView,cores[v]->modulationEnvelope,
                numSamples,nativeModPitch[v],nativeModRemaining[v]);
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
            dsp::OscillatorControlRenderer::glide(oscillatorControl,lfoView,cores[v]->portamento,
                numSamples,nativeModRemaining[v],nativeGlidePitch[v]);
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
            fmSpans[v]=dsp::OscillatorControlRenderer::fm(oscillatorControl,lfoView,cores[v]->fm,
                numSamples,nativeModPitch[v],nativeModRemaining[v],nativeFm[v],
                &cores[v]->coarse,&nativeCoarsePitch[v]);
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
            dsp::FilterControlRenderer::render(filterControl,lfoView,cores[v]->filterEnvelope,cores[v]->cutoff,
                cores[v]->keyboardOffset,cores[v]->unisonOffset,numSamples,nativeCutoffIndices[v]);

        // Native oscillator input is rendered for the entire callback before
        // the integer amplitude stage retires the voice. Keep those phase ticks.
        // The native workspace advances by two words per frame. Retain this
        // scheduling coordinate independently of Float32 gain/audio storage.
        const int gainOffset=!bypassEnv ? (((startSample-nativeWorkspaceOrigin)*2)&3) : 0;
        alignas(16) std::array<std::array<float,260>,8> amplitudeGains;
        if (!bypassEnv)
            for (int v = 0; v < activeCoreCount(); ++v) if (renderCore[v])
            {
                const auto dispatch=dsp::AmplitudeBlockRenderer::render(
                    {gainOffset},lfoView,
                    cores[v]->amplitude,numSamples,amplitudeGains[v].data());
                renderedSignal=renderedSignal || dispatch.signalDispatched;
                effectClockActive=effectClockActive || dispatch.advanceEffectClock;
            }

        for (auto* core : cores) if (core != nullptr) core->phase.setDial (params.oscillatorPhaseDial);

        const dsp::VoiceTuning tuning(render::voiceTuning(params,bypassEnv),midiNote);
        const int numUnison=tuning.unisonCount();
        const float velocityGain = dsp::AmplitudeEnvelope::velocityForDials(
            static_cast<int>(std::lround(level*127)),dsp::fractionalDial(params.ampVelocity));
        const float sy1AmpGain = dsp::AmplitudeEnvelope::gainForDial(dsp::fractionalDial(params.ampGainMultiplier));

        const auto& unison=tuning.unison;
        std::array<dsp::VoiceTuning::Core,8> coreTuning;
        std::array<float,8> coarseFrequencies;
        std::array<dsp::StereoBalance,8> coreBalances;
        for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
        {
            coreTuning[v]=tuning.prepareCore(unison.pitchCents[layoutSlot(v)]);
            const float pan=dsp::Unison::panOffset(numUnison,layoutSlot(v),params.unisonPan);
            coreBalances[v]=dsp::StereoBalance::gains(pan);
            dsp::FilterAudioRenderer::configure(cores[v]->filter,filterAudio);
        }

        for (int v = 0; v < activeCoreCount(); ++v) {
            if (cores[v] == nullptr) continue;
            // Per-voice parameter caching
            cores[v]->oscillator.params.osc1Wave = mapWave(params.osc1WaveIndex);
            cores[v]->oscillator.stackDial = params.osc1StackDial;
            cores[v]->oscillator.params.osc2Wave = mapWave(params.osc2WaveIndex);
        }

        const bool syncEnabled = params.osc2Sync > 0.0f;
        const bool ringEnabled = params.ringMod > 0.0f;

        // FM has consumed this envelope. Staged oscillators read each run's
        // remaining envelope input before reusing its storage for audio.
        auto& oscillatorSamples=nativeModPitch;
        std::array<bool,8> fixedSpan{};
        const bool usesOscillatorEnvelope=oscillatorAudio.pitchEnvelope || oscillatorAudio.pulseEnvelope;
        if(audioFactor==1)
        {
            for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
            {
                auto& core=*cores[v];
                if(!fmSpans[v].coarseAtTarget)continue;
                using RenderPath=dsp::OscillatorSection::RenderPath;
                const auto path=core.oscillator.selectRenderPath(waveTableBankPtr,syncEnabled,ringEnabled,fmSpans[v].hasFm);
                if(path==RenderPath::frame)continue;
                const dsp::OscillatorAudioInput input{.firstFrequency=coreTuning[v].first,
                    .secondFrequency=coreTuning[v].second,.pulseWidth=params.pulseWidth,.mix=params.oscMix,.subGain=params.subOscGain,.sync=syncEnabled,.ring=ringEnabled};
                dsp::OscillatorAudioRenderer::renderFixedRuns(core.oscillator,oscillatorAudio,input,lfoView,
                    nativeGlidePitch[v],bend,waveTableBankPtr,oscillatorSamples[v].data(),numSamples,
                    path==RenderPath::coupledRun ? nativeFm[v].data() : nullptr,
                    usesOscillatorEnvelope ? nativeModPitch[v].data() : nullptr);
                fixedSpan[v]=true;
            }
        }

#if SYNTH1X_DIODE_PAIR
        if constexpr(filterRender==FilterRender::DeferredNote)
        {
            if(activeCoreCount()!=1 || !renderCore[0] || (audioFactor==1 && !fixedSpan[0]))
                finishDeferredFilters(outputBuffer,startSample,numSamples,*pending);
            else if(audioFactor==1 || !pending->voice)
            {
                deferred->voice=this;
                deferred->core=cores[0];
                deferred->balance=coreBalances[0];
                deferred->gain=params.masterVolume;
                std::copy_n(nativeCutoffIndices[0].data(),numSamples,deferred->cutoff.data());
                std::copy_n(amplitudeGains[0].data()+gainOffset,numSamples,deferred->amplitude.data());
                if(audioFactor==1)
                {
                    std::copy_n(oscillatorSamples[0].data(),numSamples,deferred->samples.data());
                    return;
                }
            }
        }
#endif
        const float overallGain=bypassEnv ? sy1AmpGain*params.masterVolume*velocityGain : params.masterVolume;
        const auto writeFrame=[&](int frame,float left,float right) {
            if (outputBuffer.getNumChannels()>=2)
            {
                outputBuffer.addSample(0,startSample+frame,left);
                outputBuffer.addSample(1,startSample+frame,right);
            }
            else
                outputBuffer.addSample(0,startSample+frame,(left+right)*0.5f);
        };

#if SYNTH1X_DIODE_PAIR
        bool mixedPair=false;
        if constexpr(filterRender==FilterRender::PairedCores)
        {
            // Pair only independent, already-rendered oscillator spans.
            bool pairFilterSpan=audioFactor==1 && numSamples>0 && !filterAudio.bypass && !offline::bypassFilter()
                && dsp::Filter::supportsPairedMode(filterAudio.type) && activeCoreCount()>1;
            std::array<int,8> filterSlots{};
            int filterCount=0;
            if(pairFilterSpan)
                for(int v=0;v<activeCoreCount();++v)if(renderCore[v])
                {
                    if(!fixedSpan[v])
                    {
                        pairFilterSpan=false;
                        break;
                    }
                    filterSlots[filterCount++]=v;
                }
            if(pairFilterSpan && filterCount>1)
            {
                mixedPair=true;
                int i=0;
                for(;i+1<filterCount;i+=2)
                {
                    const int a=filterSlots[i],b=filterSlots[i+1];
                    const auto& firstCutoff=nativeCutoffIndices[a];
                    const auto& secondCutoff=nativeCutoffIndices[b];
                    cores[a]->filter.renderPair(cores[b]->filter,
                        oscillatorSamples[a].data(),oscillatorSamples[b].data(),
                        numSamples,firstCutoff.data(),secondCutoff.data());
                }
                if(i<filterCount)
                {
                    const int v=filterSlots[i];
                    auto& buffer=oscillatorSamples[v];
                    for(int j=0;j<numSamples;++j)
                        buffer[j]=dsp::FilterAudioRenderer::process(cores[v]->filter,filterAudio,
                            {buffer[j],nativeCutoffIndices[v][j]});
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
                        amplifier.processSample(sample,1.0f,coreBalances[v],left,right);
                        combinedL[frame]+=left;
                        combinedR[frame]+=right;
                    }
                }
                for(int frame=0;frame<numSamples;++frame)
                    writeFrame(frame,combinedL[frame]*overallGain,combinedR[frame]*overallGain);
            }
        }
        if (!mixedPair)
#endif
        for (int i = 0; i < numSamples; ++i)
        {
            const auto pitch=dsp::OscillatorAudioRenderer::pitchAt(lfoView,i);

            float combinedL = 0.0f;
            float combinedR = 0.0f;
            std::array<float,16> highLeft,highRight;
            if(audioFactor>1)
            {
                std::fill_n(highLeft.data(),audioFactor,0.0f);
                std::fill_n(highRight.data(),audioFactor,0.0f);
            }

            const auto inputFor=[&](int v) {
                auto coreFrequency=coreTuning[v];
                if(nativeCoarsePitch[v][i]!=cores[v]->coarse.target)
                {
                    // Base/fine inputs are fixed for this render span. Only a
                    // changed receiver exponent needs another frequency map.
                    // First use always assigns; no cache crosses span boundaries.
                    if(i==0 || nativeCoarsePitch[v][i]!=nativeCoarsePitch[v][i-1])
                        coarseFrequencies[v]=tuning.coarseSecond(coreTuning[v],nativeCoarsePitch[v][i],unison.pitchCents[layoutSlot(v)]);
                    coreFrequency.second=coarseFrequencies[v];
                }
                return dsp::OscillatorAudioInput {
                    coreFrequency.first,coreFrequency.second,params.pulseWidth,params.oscMix,params.subOscGain,syncEnabled,ringEnabled,
                    pitch[0]+bend,
                    pitch[1]+bend,
                    nativeGlidePitch[v][i],nativeModPitch[v][i],
                    nativeFm[v][i],
                    0};
            };

#if SYNTH1X_DIODE_PAIR
            if constexpr(filterRender==FilterRender::DeferredNote)
                if(deferred->voice)
                {
                    dsp::OscillatorAudioRenderer::process(cores[0]->oscillator,
                        oscillatorAudio,inputFor(0),lfoView,i,waveTableBankPtr,deferred->highRate+i*audioFactor,audioFactor);
                    continue;
                }
#endif
            for (int v = 0; v < activeCoreCount(); ++v)
            {
                if (!renderCore[v]) continue;
                float vEnveloped;
                if(audioFactor==1)
                {
                    const float oscSignal=fixedSpan[v] ? oscillatorSamples[v][i] : dsp::OscillatorAudioRenderer::process(cores[v]->oscillator,
                        oscillatorAudio,inputFor(v),lfoView,i,waveTableBankPtr);

                    const float vFiltered=dsp::FilterAudioRenderer::process(cores[v]->filter,filterAudio,
                        {oscSignal,nativeCutoffIndices[v][i]});

                    // Central gain stage: apply envelope to the signal before panner/unison sum.
                    vEnveloped = vFiltered;
                    if (!bypassEnv)
                        vEnveloped *= amplitudeGains[v][static_cast<size_t>(i+gainOffset)];
                }
                else
                {
                    const int factor=audioFactor;
                    const auto render=[&](int slot,float* samples) {
                        dsp::OscillatorAudioRenderer::process(cores[slot]->oscillator,
                            oscillatorAudio,inputFor(slot),lfoView,i,waveTableBankPtr,samples,factor);
                    };
                    const auto mix=[&](int slot,const float* samples,bool filtered) {
                        const float gain=bypassEnv ? 1.f : amplitudeGains[slot][static_cast<size_t>(i+gainOffset)];
                        for(int step=0;step<factor;++step)
                        {
                            const float signal=filtered ? samples[step] : dsp::FilterAudioRenderer::process(
                                cores[slot]->filter,filterAudio,{samples[step],nativeCutoffIndices[slot][i]});
                            float left,right;amplifier.processSample(signal*gain,1.f,coreBalances[slot],left,right);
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
                            pending->core->filter.renderPairRun(cores[v]->filter,pending->highRate+i*factor,
                                first.data(),factor,pending->cutoff[i],nativeCutoffIndices[v][i]);
                            // Accumulate each note separately to preserve the output rounding order.
                            pending->mixOversampledFrame(i,startSample);
                            mix(v,first.data(),true);
                            continue;
                        }
                    }
                    if constexpr(filterRender==FilterRender::PairedCores)
                    {
                        // Filter adjacent active cores together and sum them in voice order.
                        if(v+1<activeCoreCount() && renderCore[v+1])
                        {
                            std::array<float,16> second;
                            render(v+1,second.data());
                            cores[v]->filter.renderPairRun(cores[v+1]->filter,first.data(),second.data(),factor,
                                nativeCutoffIndices[v][i],nativeCutoffIndices[v+1][i]);
                            mix(v,first.data(),true);
                            mix(v+1,second.data(),true);
                            ++v;
                            continue;
                        }
                    }
#endif
                    mix(v,first.data(),false);
                    continue;
                }

                float vL, vR;
                amplifier.processSample (vEnveloped, 1.0f, coreBalances[v], vL, vR);
                combinedL += vL;
                combinedR += vR;
            }

            if(audioFactor>1)
            {
                for(int step=0;step<audioFactor;++step)
                {
                    audioLeft[(startSample+i-audioChunkStart)*audioFactor+step]+=highLeft[step]*overallGain;
                    audioRight[(startSample+i-audioChunkStart)*audioFactor+step]+=highRight[step]*overallGain;
                }
                continue;
            }
            combinedL *= overallGain;
            combinedR *= overallGain;

            // Native resonant voices exceed unity. Preserve floating-point
            // headroom instead of introducing per-voice hard distortion.
            writeFrame(i,combinedL,combinedR);
        }
#if SYNTH1X_DIODE_PAIR
        if constexpr(filterRender==FilterRender::DeferredNote)
        {
            if(deferred->voice)return;
            if(pending->voice)pending->finish();
        }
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
