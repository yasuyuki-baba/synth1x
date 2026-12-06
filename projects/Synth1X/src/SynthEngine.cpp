#include "offline/RenderDiagnostics.h"
#include "render/ReceiverParameterMapping.h"
#if defined(SYNTH1X_HOST_PROFILING)
#include "HostCallbackProfile.h"
#endif
#include "dsp/StackTableData.h"
#include "dsp/OscillatorTuning.h"
#include "SynthEngine.h"
#include "patch/Synth1ControlPromotion.h"
#include "render/OutputConfiguration.h"
#include "render/SharedModulationConfiguration.h"
#include <array>
#include <cmath>

namespace synth1x
{
    SynthEngine::SynthEngine() : synth(sharedModulation.arpeggioRandom())
    {
        synth.params = &params;
        synth.corePool = &corePool;
        synth.modulation=&sharedModulation;
        synth.controllerSettings=&renderHistory.controllerRoutes;
        waveTableBank = std::make_unique<synth1x::WaveTableBank>();
        
        for (int i = 0; i < 32; ++i)
        {
            auto* voice = new SynthVoice (params,phaseRandom,corePool);
            voice->setWaveTableBank (waveTableBank.get());
            synth.addVoice (voice);
        }
            
        synth.addSound (new SynthSound());
    }

    void SynthEngine::applyReceiverParameter(int index,float normalized) noexcept
    {
        if(render::filterParameter(index)){applyFilterParameter(index,normalized);return;}
        const float previousFine=params.globalFineTune;
        render::applyReceiverParameter(params,index,promoteNormalizedSource(normalized),renderHistory.nativeMidiRoutingLoadHistory);
        if(index==2)corePool.setOsc2Coarse(dsp::OscillatorTuning::coarseExponent(params.osc2PitchSemis),false);
        if(index==45)corePool.setControllerDial(45,static_cast<int>(currentSampleRate));
        // OSC2 Fine/tracking republishes the current coarse frequency; master
        // Fine does so only when its resolved fine value actually changes.
        if(index==3 || index==4 || (index==72 && params.globalFineTune!=previousFine))corePool.refreshOsc2Frequency();
    }

    void SynthEngine::applyFilterParameter(int index,float normalized) noexcept
    {
        render::applyFilterParameter(params,index,promoteNormalizedSource(normalized),renderHistory.nativeMidiRoutingLoadHistory);
        updateFilterEnvelopeConfiguration();
        restartFilterCutoff();
    }

    void SynthEngine::updateFilterEnvelopeConfiguration() noexcept
    {
        for(int i=0;i<synth.getNumVoices();++i)
            if(auto* voice=dynamic_cast<SynthVoice*>(synth.getVoice(i));voice && voice->isVoiceActive())
                voice->updateFilterEnvelopeConfiguration();
    }

    void SynthEngine::restartFilterCutoff() noexcept
    {
        corePool.restartFilterCutoff();
    }

    void SynthEngine::requestPhaseReset()
    {
        synth.controllers.reset(renderHistory.controllerResetOnLoad);
        const float exponent=dsp::OscillatorTuning::coarseExponent(params.osc2PitchSemis);
        corePool.setOsc2Coarse(exponent,true);
        // Full loads restart the native cutoff/FM receiver clocks even when
        // dials are equal; sounding physical cores retain their current values.
        for(int destination:{19,45})
        {
            corePool.setControllerDial(destination,static_cast<int>(currentSampleRate));
        }
        sharedModulation.requestReload();
        corePool.requestPhaseReset();
    }

    void SynthEngine::setOversamplingFactor(int factor) noexcept
    {
        if(!dsp::OversamplingSettings::valid(factor) || (factor==1 && audioFactor==1))return;
        audioFactor=factor;
        corePool.setAudioFactor(currentSampleRate,factor);
        audioDownsamplers.setFactor(factor);
        outputPipeline.setOversamplingFactor(factor);
        for(int i=0;i<synth.getNumVoices();++i)
            if(auto* voice=dynamic_cast<SynthVoice*>(synth.getVoice(i)))
                voice->setAudioOutput(factor,oversampledAudio[0].data(),oversampledAudio[1].data());
    }

    void SynthEngine::prepareToPlay (float sampleRate, int samplesPerBlock)
    {
        // The native host's mains/sample-rate/block-size cycle retains held
        // voices and physical allocation. Keep that history for the audited
        // sine-tremolo route, updating component rates without resetting state.
        const bool rateChanged = currentSampleRate != sampleRate;
        const bool preserveVoices = !sharedModulation.isInitial()
            && params.playMode == 0
            && (params.lfo1.on || params.lfo2.on);
        if(!preserveVoices || rateChanged)audioDownsamplers.reset();
        currentSampleRate = sampleRate;
        outputPipeline.prepareGain(sampleRate,preserveVoices);
        if (!preserveVoices)
        {
            synth.allNotesOff (0, false);
            synth.resetAllocation();
        }
        synth.setPlaybackRate (sampleRate, preserveVoices);
        synth.arpeggiator.prepare (sampleRate);
        // The native sample-rate setter preserves running clocks and applies
        // one sample of slew before rescaling their period/counter.
        sharedModulation.retimeClocks(sampleRate);
        globalSampleCount = 0;
        params.globalSampleCount = 0;
        previousPlayMode = params.playMode;
        previousUnisonVoices=params.unisonVoices;
        previousPolyphony=params.polyphony;
        outputPipeline.prepareProcessors(sampleRate,!sharedModulation.isInitial());
        sharedModulation.prepareBlock(samplesPerBlock);

        initWaveTables (sampleRate);
        
        ::synth1x::audio::ProcessSpec spec { sampleRate, (uint32_t) samplesPerBlock, 2 };
        // Native idle reprepare retains physical oscillator phase requests.
        // Keep this behavior within the audited imported sine-tremolo route.
        const bool preservePhase=!sharedModulation.isInitial() && params.playMode==0
            && params.unisonVoices==1 && params.polyphony==1
            && (params.lfo1.on || params.lfo2.on);
        if (!preserveVoices) corePool.prepare(spec,preservePhase);
        else if (rateChanged) corePool.updateSampleRate(spec);
        outputPipeline.prepareEffects(spec,preserveVoices,rateChanged);
        
        for (int i = 0; i < synth.getNumVoices(); ++i)
        {
            if (auto* voice = dynamic_cast<SynthVoice*> (synth.getVoice(i))) {
                if (!preserveVoices) voice->prepare (sampleRate);
                else if (rateChanged) voice->updateSampleRate (sampleRate);
                voice->setWaveTableBank (waveTableBank.get());
                voice->setGlobalLfoBlock (&sharedModulation.block());
            }
        }
        if(audioFactor>1)setOversamplingFactor(audioFactor);
    }

    namespace
    {
        constexpr auto nativeLength = dsp::oscillatorSine.size();
        constexpr auto nativeBandSamples = nativeLength * dsp::oscillatorBorders.size();
        static_assert(nativeLength * WaveTableBank::fineDensity == dsp::StackTableData::length);

        struct NativeWaveTables
        {
            std::array<float,nativeBandSamples> saw, square, triangle;
            std::array<float,nativeLength> sine;

            NativeWaveTables()
            {
                copyNativeSamples(saw,dsp::StackTableData::saw);
                copyNativeSamples(square,dsp::StackTableData::square);
                copyNativeSamples(triangle,dsp::StackTableData::triangle);
                copyNativeSamples(sine,dsp::StackTableData::sine);
            }

        private:
            template<std::size_t size>
            static void copyNativeSamples(std::array<float,size>& native,const float* fine) noexcept
            {
                for (std::size_t i = 0; i < native.size(); ++i)
                    native[i] = fine[i * WaveTableBank::fineDensity];
            }
        };
    }

    void SynthEngine::initWaveTables (float sampleRateForTables)
    {
        // prepareToPlay initializes the shared cycles before rendering.
        static const NativeWaveTables native;
        const float nyquist = sampleRateForTables * 0.5f;
        waveTableBank->setAliasBorderHz(nyquist);

        ShapeTables banded;
        for (const auto border : dsp::oscillatorBorders)
            banded.infos.push_back({banded.infos.size() * nativeLength,nativeLength,border});

        banded.sharedSampleCount = nativeBandSamples;
        banded.fineSamples = dsp::StackTableData::saw;
        banded.sharedSamples = native.saw.data();
        waveTableBank->setShapeTables(0,banded);
        waveTableBank->setShapeTables(5,banded);

        banded.fineSamples = dsp::StackTableData::square;
        banded.sharedSamples = native.square.data();
        waveTableBank->setShapeTables(1,banded);

        banded.fineSamples = dsp::StackTableData::triangle;
        banded.sharedSamples = native.triangle.data();
        waveTableBank->setShapeTables(2,std::move(banded));

        ShapeTables sine;
        sine.infos.push_back({0,nativeLength,nyquist});
        sine.fineSamples = dsp::StackTableData::sine;
        sine.sharedSamples = native.sine.data();
        sine.sharedSampleCount = nativeLength;
        waveTableBank->setShapeTables(3,std::move(sine));
    }

    void SynthEngine::releaseResources()
    {
        // Keep native tone delay samples until the next prepare can decide
        // whether this is a rate change. Other prepares reset EQ as before.
        const bool retainTone = !sharedModulation.isInitial() && params.playMode == 0
            && (params.lfo1.on || params.lfo2.on);
        outputPipeline.release(retainTone);
    }

    void SynthEngine::applyNativeLfoHistory(const dsp::LfoHistoryEvent& event) noexcept
    { sharedModulation.applyHistory(event,params.hostBpm); }

    void SynthEngine::render (::synth1x::audio::AudioBuffer<float>& buffer,
                             ::synth1x::audio::MidiBuffer& midiMessages,
                             int startSample,
                             int numSamples)
    {
        // Running MIDI offsets must not enter mapper caches or saved presets.
        struct RestoreMappedControls
        {
            RenderControls& target;RenderControls base;const uint64_t& sampleCount;
            ~RestoreMappedControls(){target=base;target.globalSampleCount=sampleCount;}
        } restore{params,params,globalSampleCount};
        synth.nativeOmniInput=renderHistory.nativeMidiRoutingLoadHistory;
        const audio::ScopedValueSetter<const RenderControls*> mapped(synth.mappedControls, &restore.base);
        synth.applyActiveControllerDials();
        const auto sharedSettings=render::sharedModulation(params,renderHistory);
        sharedModulation.synchronize(sharedSettings,currentSampleRate);
        corePool.setPhaseDial(params.oscillatorPhaseDial);
        corePool.setGroupCount(params.unisonVoices);
        // Prepare each shared sample once, including silence and MIDI subregions.
        // Hosts may send more samples than their advertised block size. Chunking
        // reuses prepared storage without allocating on the audio thread.
        const int capacity = sharedModulation.capacity();
        int audioChunkStart=startSample;
        auto convertAudio=[&](int start,int count) {
            bool nonzero=false;
            for(int frame=0;frame<count;++frame)
            {
                const int offset=(start+frame-audioChunkStart)*audioFactor;
                const auto output=audioDownsamplers.process(oversampledAudio[0].data()+offset,
                    oversampledAudio[1].data()+offset);
                nonzero=nonzero || output[0]!=0 || output[1]!=0;
                if(buffer.getNumChannels()==1)buffer.setSample(0,start+frame,(output[0]+output[1])*.5f);
                else for(int channel=0;channel<2;++channel)buffer.setSample(channel,start+frame,output[channel]);
            }
            return !nonzero;
        };
        auto processOutput=[&](const VoiceDispatcher::OutputRegion& region) {
       #if defined(SYNTH1X_HOST_PROFILING)
        hostprofile::Scope phase(hostprofile::current.effects);
       #endif
        const int outputStart=region.startSample,outputFrames=region.numSamples;
        const bool inputSilent=audioFactor>1 ? convertAudio(outputStart,outputFrames) : region.inputSilent;
        const auto settings=render::outputSettings(params);
        const auto panControls=settings.panLfo
            ? render::outputPanControls(params,&sharedModulation.block(),outputStart) : dsp::ReceiverLfoView{};
        outputPipeline.process(buffer,outputStart,outputFrames,settings,
            {currentSampleRate,capacity,offline::bypassEffects(),inputSilent,synth.midiVolume(),
             audioFactor==1 && region.pauseEffectClock},panControls);
        };
        if (previousPlayMode != params.playMode)
        {
            if(!renderHistory.nativeMidiRoutingLoadHistory)synth.allNotesOff (0, false);
            // Mode admission precedes a group-size update. Growing the group
            // afterward must not resurrect keys released at that boundary.
            else if(params.playMode!=0)corePool.releaseKeysAbove(previousUnisonVoices);
            previousPlayMode = params.playMode;
        }
        previousUnisonVoices=params.unisonVoices;
        // A changed limit releases any held keys outside the new render range.
        if(params.playMode!=0 && previousPolyphony!=params.polyphony)
            corePool.releaseKeysAbove(params.polyphony);
        previousPolyphony=params.polyphony;
        assert (capacity > 0);
        if (capacity <= 0) return;
        const auto outputSink=[](void* context,const VoiceDispatcher::OutputRegion& region) {
            (*static_cast<decltype(processOutput)*>(context))(region);
        };
        auto nextMidi=midiMessages.findNextSamplePosition(startSample);
        for (int offset = 0; offset < numSamples;)
        {
            // MIDI defines each input region before the workspace limit is
            // applied. A MIDI event restarts that region's 256-frame budget.
            const int position=startSample+offset;
            while(nextMidi!=midiMessages.cend() && nextMidi->samplePosition<=position)++nextMidi;
            int size = std::min ({capacity,256,numSamples - offset});
            if(nextMidi!=midiMessages.cend())size=std::min(size,nextMidi->samplePosition-position);
            audioChunkStart=startSample+offset;
            if(audioFactor>1)
            {
                for(auto& channel:oversampledAudio)std::fill_n(channel.data(),size*audioFactor,0.f);
                for(int i=0;i<synth.getNumVoices();++i)
                    if(auto* voice=dynamic_cast<SynthVoice*>(synth.getVoice(i)))voice->setAudioChunkStart(audioChunkStart);
            }
            sharedModulation.beginChunk(startSample+offset);
            {
               #if defined(SYNTH1X_HOST_PROFILING)
                hostprofile::Scope phase(hostprofile::current.synthesis);
               #endif
                synth.renderRegion (buffer, midiMessages, startSample + offset, size,
                    &processOutput,+outputSink);
            }
            globalSampleCount += static_cast<uint64_t> (size);
            params.globalSampleCount = globalSampleCount;
            offset += size;
        }

    }
}
