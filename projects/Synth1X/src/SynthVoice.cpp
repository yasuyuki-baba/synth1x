#include "SynthVoiceRender.h"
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
    SynthVoice::SynthVoice (RenderControls& sharedParams, dsp::OscillatorPhaseRandom& sharedPhaseRandom,
                            VoiceCorePool& sharedPool)
        : params (sharedParams), phaseRandom (sharedPhaseRandom), pool (sharedPool)
    {
    }

    void SynthVoice::releaseCores() noexcept
    {
        for (auto* core : cores) if (core != nullptr) pool.release(*this,*core);
        cores.fill(nullptr);
        assignedCount = 0;
    }

    void SynthVoice::retireNote() noexcept
    {
        // Relinquish ownership but retain read-only views of the last physical
        // group. The next assignment replaces these views in releaseCores().
        for(auto* core:cores)if(core!=nullptr)pool.release(*this,*core);
        lifecycle.retired();
        clearCurrentNote();
    }

    void SynthVoice::detachCore (VoiceCore& stolen) noexcept
    {
        for (auto& core : cores) if (core == &stolen) core = nullptr;
        if (!startingNote && std::all_of(cores.begin(),cores.end(),[](auto* core) { return core == nullptr; }))
            stopNote(0,false);
    }

    bool SynthVoice::canPlaySound (::synth1x::audio::Sound* sound)
    {
        return true;
    }

    void SynthVoice::prepare (float newSampleRate)
    {
        retireNote();
        lifecycle.consumeTransition();
        sampleRate = newSampleRate;
        ::synth1x::audio::ProcessSpec spec { newSampleRate, 512, 2 };

        if (sampleRate > 0) {
            amplifier.prepare (spec);
            dsp::ModulationEnvelope::prepare();
            dsp::FrequencyModulation::prepare();
        }

    }

    void SynthVoice::updateSampleRate (float newSampleRate)
    {
        sampleRate = newSampleRate;
        // Imported native envelopes reconfigure their durations without note-on.
        // Logical ownership and physical oscillator phases remain untouched.
        if (isVoiceActive()) updateEnvelopeConfiguration();
    }

    void SynthVoice::startNote (int midiNoteNumber, float velocity,
                                 ::synth1x::audio::Sound*, int)
    {
        const auto transition=lifecycle.next();
        lifecycle.noteStarted();
        midiNote = midiNoteNumber;
        level = velocity;
        filterVelocityLevel=dsp::FilterPerformance::velocityLevel(static_cast<int>(std::lround(velocity*127.0f)));

        const bool nativeGlide = !params.portamentoAuto || transition.glide;

        const int activeCores = std::clamp (params.unisonVoices, 1, 8);
        auto startCore = [&](int i)
        {
            auto& core = *cores[i];
            core.filterMidiNote=midiNoteNumber;core.noteHeld=true;
            const bool wasActive=core.amplitude.isActive();
            const auto reuse=dsp::CoreReusePolicy::select(wasActive);
            core.portamento.setDuration(dsp::Portamento::timeSeconds(params.sourcePortamentoDial),static_cast<int>(sampleRate));
            core.portamento.setNote(midiNoteNumber,nativeGlide,
                static_cast<int>(params.octaveBase*12+params.keyShift));
            core.oscillator.params.osc1Wave = mapWave(params.osc1WaveIndex);
            core.oscillator.params.osc2Wave = mapWave(params.osc2WaveIndex);
            const float coarse=dsp::OscillatorTuning::coarseExponent(params.osc2PitchSemis);
            if(core.coarse.target!=coarse)core.coarse.set(coarse,false);
            core.coarse.noteOn();
            core.phase.setDial(params.oscillatorPhaseDial);
            if (core.phase.start(phaseRandom,activeCores,i,params.unisonPhaseDial))
            {
                core.oscillator.resetFmPhase();
                core.oscillator.osc1.setPhaseFixed27(core.phase.osc1);
                core.oscillator.osc2.setPhaseFixed27(core.phase.osc2);
                core.oscillator.stackPhases=core.phase.lanes;
                core.oscillator.subSharedPhase=core.phase.osc1;
            }
            // Physical core reuse is separate from logical note state.
            if(reuse.resetFilter)core.filter.reset();
            if(reuse.resetFilterEnvelope)core.filterEnvelope.reset();
            configureAmplitude(core,true);
            core.amplitude.noteOn();
            configureModulationEnvelope(core);
            core.modulationEnvelope.noteOn();
            if(reuse.settleFm)core.fm.settle=true;
            core.fm.noteOn();
        };
        if (transition.legato())
        {
            // Mono binds the first physical group. A larger group retains the
            // continuing cores and admits its additional cores as new notes.
            const auto previous=cores;
            std::array<bool,8> started {};
            startingNote=true;
            releaseCores();
            assignedCount=activeCores;
            for(int i=0;i<activeCores;++i)
            {
                cores[i]=pool.claim(*this,32,i);
                const bool continuing=cores[i]->noteHeld && std::find(previous.begin(),previous.end(),cores[i])!=previous.end();
                if(!continuing){startCore(i);started[i]=true;}
                else
                {
                    auto& core=*cores[i];
                    core.coarse.refresh();
                    core.portamento.setDuration(dsp::Portamento::timeSeconds(params.sourcePortamentoDial),static_cast<int>(sampleRate));
                    core.portamento.setNote(midiNoteNumber,nativeGlide,
                        static_cast<int>(params.octaveBase*12+params.keyShift));
                }
            }
            startingNote=false;
            updateEnvelopeConfiguration();
            for(int i=0;i<activeCores;++i)
                if(started[i])
                {cores[i]->filterEnvelope.noteOn();cores[i]->cutoff.settle();}
            lifecycle.consumeTransition();
            return;
        }
        lifecycle.consumeTransition();
        releaseCores();
        startingNote = true;
        assignedCount = activeCores;
        for (int i = 0; i < activeCores; ++i)
        {
            cores[i] = pool.claim(*this,params.playMode!=0 ? 32 : params.polyphony,params.playMode!=0 ? i : -1);
            startCore(i);
        }
        startingNote = false;
        updateEnvelopeConfiguration();

        for (auto* core : cores) if (core != nullptr) { core->filterEnvelope.noteOn(); core->cutoff.settle(); }

    }

    void SynthVoice::stopNote (float, bool allowTailOff)
    {
        const auto action=lifecycle.stop(allowTailOff);
        if(action==dsp::VoiceLifecycle::StopAction::Preserve)return;
        if(action==dsp::VoiceLifecycle::StopAction::Release)
        {
            for(auto* core:cores)if(core!=nullptr)core->releaseKey();
        }
        else
        {
            // An immediate stop relinquishes the logical voice. During
            // a legato reassignment startVoice replaces its note bookkeeping.
            // Native mono retriggers from the sounding envelope/filter state;
            // Logical bookkeeping replacement must not reset that physical core.
            for (auto* core : cores) if (core != nullptr) { core->filterEnvelope.reset(); core->amplitude.reset(); core->modulationEnvelope.reset(); core->noteHeld=false; }
            retireNote();
        }
    }

    void SynthVoice::pitchWheelMoved (int) {}

    void SynthVoice::controllerMoved (int, int) {}

    void SynthVoice::renderNextBlock(audio::AudioBuffer<float>& outputBuffer,int startSample,int numSamples)
    {
        renderBlock<FilterRender::Immediate>(outputBuffer,startSample,numSamples);
    }

    void SynthVoice::configureAmplitude (VoiceCore& core,bool noteAssignment) const noexcept
    {
        dsp::VoiceEnvelopeConfigurator::amplitude(core.amplitude,core.amplitudeReferenceVelocity,
            render::amplitudeEnvelope(params),level,sampleRate,noteAssignment);
    }

    void SynthVoice::configureModulationEnvelope (VoiceCore& core) const noexcept
    {
        dsp::VoiceEnvelopeConfigurator::modulation(core.modulationEnvelope,render::modulationEnvelope(params),sampleRate);
    }

    void SynthVoice::updateEnvelopeConfiguration()
    {
        // Every caller configures the same caller-owned physical VCA state.
        for (int v = 0; v < activeCoreCount(); ++v) if (cores[v] != nullptr)
        {
            configureAmplitude(*cores[v]);configureModulationEnvelope(*cores[v]);
        }
        const float coarse=dsp::OscillatorTuning::coarseExponent(params.osc2PitchSemis);
        for(int v=0;v<activeCoreCount();++v)if(auto* core=cores[v];core!=nullptr && core->coarse.target!=coarse)
            core->coarse.set(coarse,core->modulationEnvelope.isActive());
        updateFilterEnvelopeConfiguration();
    }

    void SynthVoice::updateFilterEnvelopeConfiguration()
    {
        const auto filterSettings=render::filterEnvelope(params);
        const auto layout = dsp::Unison::layout(params.unisonVoices,
            dsp::fractionalDial(params.unisonDetune),params.unisonPitchDial);
        for (int v = 0; v < activeCoreCount(); ++v)
        {
            if (cores[v] == nullptr) continue;
            auto& core = *cores[v];
            core.unisonOffset = layout.filterIndex[layoutSlot(v)];
            // CVcf keeps its note while a legato assignment retunes only CVCO.
            const int filterNote=core.filterMidiNote;
            dsp::VoiceEnvelopeConfigurator::filterWithVelocityLevel(core.filterEnvelope,core.keyboardOffset,core.unisonOffset,
                filterSettings,filterNote,filterVelocityLevel,sampleRate);
        }
        // VCO pitch decay continues after MIDI note-off, while VCA releases.
    }

    void SynthVoice::setWaveTableBank (const synth1x::WaveTableBank* bank)
    {
        waveTableBankPtr = bank;
    }
}
