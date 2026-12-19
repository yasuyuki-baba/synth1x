#include "VoiceDispatcher.h"
#include "SynthVoice.h"
#include "VoiceCorePool.h"
#include "RenderControls.h"
#include "dsp/SharedModulationRuntime.h"
#include "dsp/OscillatorTuning.h"
#include "render/ControllerMapping.h"
#include "render/LfoViews.h"
#include "render/SharedModulationConfiguration.h"
#include <algorithm>
#include <optional>

namespace synth1x
{
    namespace
    {
        int logicalVoiceLimit (const RenderControls* params, int available)
        {
            if (params == nullptr) return available;
            const int physical = std::clamp (params->polyphony, 1, 32);
            return std::min (available, physical);
        }
    }

    void VoiceDispatcher::voiceAdded(audio::Voice& voice) noexcept
    {
        // VoiceBank only appends, so the render loop can reuse this type check.
        allVoicesAreSynth = allVoicesAreSynth && dynamic_cast<SynthVoice*>(&voice) != nullptr;
    }

    void VoiceDispatcher::trackLfoKey(const ::synth1x::audio::MidiMessage& message)
    {
        const int channel=message.getChannel();
        if(channel>=1 && channel<=16)
        {
            const size_t c=static_cast<size_t>(channel-1);
            if(message.isAllNotesOff() || message.isAllSoundOff())
            {inputKeys[c].fill(false);inputSustain[c]=false;}
            if(message.isController() && message.getControllerNumber()==64)
            {
                inputSustain[c]=message.getControllerValue()>=64;
                if(!inputSustain[c] && modulation!=nullptr)
                    for(int key=0;key<128;++key)if(!inputKeys[c][key])modulation->releaseKey(channel,key);
                return;
            }
            if(message.isNoteOnOrOff())
            {
                inputKeys[c][message.getNoteNumber()]=message.isNoteOn();
                if(message.isNoteOff() && inputSustain[c])return;
            }
        }
        if(modulation!=nullptr && params!=nullptr)
            modulation->trackKey(message,render::sharedModulation(*params));
    }

    void VoiceDispatcher::rememberKeyDown(int channel,int note,float velocity)
    {
        const size_t c=static_cast<size_t>(channel-1);
        physicalKeys[c][note]=true;heldOrder[c][note]=++noteOrder;heldVelocity[c][note]=velocity;
    }

    bool VoiceDispatcher::hasHeldKey(int channel) const noexcept
    {
        const auto& keys=heldOrder[static_cast<size_t>(channel-1)];
        return std::any_of(keys.begin(),keys.end(),[](auto order){return order!=0;});
    }

    void VoiceDispatcher::noteOn (int midiChannel, int midiNoteNumber, float velocity)
    {
        if (!dispatchingArpeggiator && midiChannel>=1 && midiChannel<=16 && midiNoteNumber>=0 && midiNoteNumber<128)
            trackLfoKey(::synth1x::audio::MidiMessage::noteOn(midiChannel,midiNoteNumber,static_cast<float>(velocity)));
        if (midiChannel < 1 || midiChannel > 16 || midiNoteNumber < 0 || midiNoteNumber > 127) return;
        const bool overlapping=params!=nullptr && params->playMode!=0 && hasHeldKey(midiChannel);
        rememberKeyDown(midiChannel,midiNoteNumber,velocity);
        if (params == nullptr || params->playMode == 0)
        {
            ::synth1x::audio::VoiceBank::noteOn (midiChannel, midiNoteNumber, velocity);
            return;
        }
        startMonoNote(midiChannel,midiNoteNumber,velocity,overlapping);
    }

    void VoiceDispatcher::startMonoNote(int midiChannel,int midiNoteNumber,float velocity,bool overlapping)
    {
        const size_t channel = static_cast<size_t> (midiChannel - 1);
        auto* voice = soundingMonoVoice(midiChannel);
        const bool continuing = voice != nullptr && voice->isVoiceActive() && voice->isPlayingChannel (midiChannel);
        if (! continuing)
            voice = dynamic_cast<SynthVoice*> (findFreeVoice (getSound(0), midiChannel, midiNoteNumber, true));
        if (voice == nullptr) return;
        const auto transition=continuing && overlapping && params->playMode==2 ? dsp::NoteTransitionKind::Legato
            : continuing ? dsp::NoteTransitionKind::RetainedRetrigger
            : dsp::NoteTransitionKind::Retrigger;
        voice->setNextTransition({transition,params->sourcePortamentoDial>0.0f && (!params->portamentoAuto || overlapping)});
        startVoice (voice, getSound(0), midiChannel, midiNoteNumber, velocity);
        monoVoices[channel] = voice;
    }

    SynthVoice* VoiceDispatcher::soundingMonoVoice(int channel) const noexcept
    {
        return nativeOmniInput && corePool!=nullptr ? corePool->primaryOwner()
            : monoVoices[static_cast<size_t>(channel-1)];
    }

    bool VoiceDispatcher::resumeHeldMonoKey(int channel,SynthVoice& voice)
    {
        const size_t c=static_cast<size_t>(channel-1);
        int previous=-1;uint64_t newest=0;
        for(int key=0;key<128;++key)
            if(heldOrder[c][key]>newest){newest=heldOrder[c][key];previous=key;}
        if(previous<0 || previous==voice.getCurrentlyPlayingNote())return false;
        const auto transition=params->playMode==2 ? dsp::NoteTransitionKind::Legato
            : dsp::NoteTransitionKind::RetainedRetrigger;
        voice.setNextTransition({transition,params->sourcePortamentoDial>0.0f});
        startVoice(&voice,getSound(0),channel,previous,heldVelocity[c][previous]);
        monoVoices[c]=&voice;
        return true;
    }

    void VoiceDispatcher::noteOff (int channel, int note, float velocity, bool tail)
    {
        if (!dispatchingArpeggiator && channel >= 1 && channel <= 16 && note >= 0 && note < 128)
            trackLfoKey(::synth1x::audio::MidiMessage::noteOff(channel,note));
        if (params == nullptr || params->playMode == 0 || channel < 1 || channel > 16 || note < 0 || note > 127)
        {
            if(nativeOmniInput && channel>=1 && channel<=16 && note>=0 && note<128)
            {
                const size_t c=static_cast<size_t>(channel-1);physicalKeys[c][note]=false;
                if(!sustainDown[c])heldOrder[c][note]=0;
            }
            ::synth1x::audio::VoiceBank::noteOff (channel, note, velocity, tail);
            return;
        }
        const size_t c = static_cast<size_t> (channel - 1);
        physicalKeys[c][note]=false;
        if(sustainDown[c])
        {
            ::synth1x::audio::VoiceBank::noteOff(channel,note,velocity,tail);return;
        }
        heldOrder[c][note] = 0;
        auto* voice = soundingMonoVoice(channel);
        if (voice != nullptr && voice->isVoiceActive() && voice->isPlayingChannel (channel)
            && voice->getCurrentlyPlayingNote() == note)
        {
            if(resumeHeldMonoKey(channel,*voice))return;
        }
        ::synth1x::audio::VoiceBank::noteOff (channel, note, velocity, tail);
    }

    void VoiceDispatcher::handleSustainPedal(int channel,bool down)
    {
        if(!dispatchingArpeggiator && channel>=1 && channel<=16)
            trackLfoKey(::synth1x::audio::MidiMessage::controllerEvent(channel,64,down ? 127 : 0));
        if(channel>0 && channel<=16)
        {
            const size_t c=static_cast<size_t>(channel-1);sustainDown[c]=down;
            if(!down && params!=nullptr && params->playMode!=0)
            {
                for(int key=0;key<128;++key)if(!physicalKeys[c][key])heldOrder[c][key]=0;
                auto* voice=soundingMonoVoice(channel);
                if(voice!=nullptr && voice->isVoiceActive() && voice->getCurrentlyPlayingNote()>=0
                    && !resumeHeldMonoKey(channel,*voice)
                    && !physicalKeys[c][voice->getCurrentlyPlayingNote()])
                    noteOff(channel,voice->getCurrentlyPlayingNote(),0,true);
            }
        }
        ::synth1x::audio::VoiceBank::handleSustainPedal(channel,down);
    }

    void VoiceDispatcher::handlePitchWheel(int channel,int value)
    {
        if(channel>=1 && channel<=16)pitchBends[static_cast<size_t>(channel-1)].set(value);
        if(channel==1)applyControllerMessage(224,value&127,value>>7);
        ::synth1x::audio::VoiceBank::handlePitchWheel(channel,value);
    }

    void VoiceDispatcher::handleChannelPressure(int channel, int pressure)
    {
        if (channel == 1)
            applyControllerMessage(0xd0, pressure, 0);
        ::synth1x::audio::VoiceBank::handleChannelPressure(channel, pressure);
    }

    void VoiceDispatcher::applyActiveControllerDials()
    {
        controllers.applyActive(*controllerSettings, [&](int destination, int dial) {
            render::applyControllerDial(*params, destination, dial);
        });
    }

    void VoiceDispatcher::applyControllerMessage(int status,int first,int second)
    {
        if(params!=nullptr && controllerSettings!=nullptr && mappedControls!=nullptr)
            controllers.message(status,first,second,*controllerSettings,[&](const midi::ControllerRoute& route, std::optional<int> dial) {
                const int destination = route.destination;
                if (dial)
                    render::applyControllerDial(*params, destination, *dial);
                else
                {
                    // Restore the exact mapped controls at this MIDI offset.
                    // A second destination can still be modulated.
                    const auto frames = params->globalSampleCount;
                    *params = *mappedControls;
                    params->globalSampleCount = frames;
                    applyActiveControllerDials();
                }
                if(destination==2)
                {
                    const float exponent=dsp::OscillatorTuning::coarseExponent(params->osc2PitchSemis);
                    if(corePool!=nullptr)corePool->setOsc2Coarse(exponent,false);
                }
                if(corePool!=nullptr)corePool->setControllerDial(destination,static_cast<int>(getSampleRate()));
                if(modulation!=nullptr)
                {
                    if(destination==44 || destination==49)
                        modulation->applyHistory({dsp::LfoHistoryEvent::Kind::RandomEdit,destination,dial.value_or(route.base)},params->hostBpm);
                    if(destination==43)modulation->touchRate(0);
                    if(destination==48)modulation->touchRate(1);
                    modulation->synchronize(render::sharedModulation(*params),getSampleRate());
                }
            });
    }

    void VoiceDispatcher::handleController(int channel,int number,int value)
    {
        // Native CC121 centers the ordinary bend receiver; routed MIDI
        // inputs and the sustain latch have independent lifetimes.
        if(channel>=1 && channel<=16 && number==121)
        {
            pitchBends[static_cast<size_t>(channel-1)].set(8192);
            ::synth1x::audio::VoiceBank::handlePitchWheel(channel,8192);
        }
        if(channel==1 && number>=1 && number<=11)applyControllerMessage(0xb0,number,value);
        if (number == 7)
            channelVolume = value;
        ::synth1x::audio::VoiceBank::handleController(channel,number,value);
    }

    void VoiceDispatcher::setPlaybackRate (float rate, bool preserveNotes)
    {
        const ::synth1x::audio::ScopedValueSetter<bool> preserving (preservingNotesForRateChange, preserveNotes);
        setCurrentPlaybackSampleRate (rate);
    }

    void VoiceDispatcher::allNotesOff (int channel, bool tail)
    {
        // The voice bank calls this from its sample-rate setter. Native hot
        // reprepare retains notes; ordinary MIDI/all-notes-off still stops them.
        if (preservingNotesForRateChange) return;
        if(!dispatchingArpeggiator && modulation!=nullptr)modulation->releaseKeys(channel);
        for (int c = 0; c < 16; ++c)
            if (channel == 0 || channel == c + 1)
            {
                heldOrder[c].fill (0); heldVelocity[c].fill (0.0f); monoVoices[c] = nullptr;
                physicalKeys[c].fill(false);sustainDown[c]=false;
                if(!dispatchingArpeggiator){inputKeys[c].fill(false);inputSustain[c]=false;}
            }
        ::synth1x::audio::VoiceBank::allNotesOff (channel, tail);
    }

    ::synth1x::audio::Voice* VoiceDispatcher::findFreeVoice (::synth1x::audio::Sound* sound,
                                                                  int, int, bool steal) const
    {
        const int count = corePool != nullptr && params != nullptr && params->playMode == 0
            ? getNumVoices() : logicalVoiceLimit (params, getNumVoices());
        ::synth1x::audio::Voice* oldest = nullptr;
        int oldestIndex = -1;
        // DLL RVA0x36f30 searches cyclically after the previous polyphonic
        // slot, preserving the pending/random state of unused voices.
        // Physical core ownership is assigned separately when the note starts.
        const bool rotate = params != nullptr && params->playMode == 0;
        const int first = rotate && count > 0 ? (lastAllocatedVoice + 1) % count : 0;
        for (int offset = 0; offset < count; ++offset)
        {
            const int i = (first + offset) % count;
            auto* voice = getVoice (i);
            if (! voice->canPlaySound (sound)) continue;
            if (! voice->isVoiceActive())
            {
                lastAllocatedVoice = i;
                return voice;
            }
            if (oldest == nullptr || voice->wasStartedBefore (*oldest)) { oldest = voice; oldestIndex = i; }
        }
        if (steal) lastAllocatedVoice = oldestIndex;
        return steal ? oldest : nullptr;
    }

    void VoiceDispatcher::renderVoicesWithLfos (::synth1x::audio::AudioBuffer<float>& output, int start, int count)
    {
        if(params==nullptr)
            return renderVoiceSpan(output,start,count);

        const auto settings=render::sharedModulation(*params);
        while(count>0)
        {
            // Restart the bend horizon even when a random LFO ended the previous span early.
            const bool movingBend=std::any_of(pitchBends.begin(),pitchBends.end(),[](const auto& bend){return bend.moving();});
            const int horizon=movingBend ? std::min(count,32) : count;
            const int boundary=modulation ? modulation->randomBoundary(horizon,settings) : horizon;
            const int span=boundary>0 ? boundary : count;
            for(auto& bend:pitchBends)if(bend.moving())bend.advance(static_cast<int>(params->pitchBendRange));
            if(modulation)modulation->renderSpan(start,span,settings);
            renderVoiceSpan(output,start,span);
            start+=span;
            count-=span;
        }
    }

    void VoiceDispatcher::renderVoiceSpan (::synth1x::audio::AudioBuffer<float>& output, int start, int count)
    {
        bool renderedSignal=false,effectClockActive=false;
        // Native mono admission renders the first physical group while
        // higher polyphonic cores retain their paused receiver history.
        const bool primaryOnly=nativeOmniInput && params!=nullptr && params->playMode!=0 && corePool!=nullptr;
        const auto* primary=primaryOnly ? corePool->primaryOwner() : nullptr;
#if SYNTH1X_DIODE_PAIR
        const bool pairableFilter=params!=nullptr && dsp::Filter::supportsPairedMode(params->filterType);
        const bool usePairedFilter=pairableFilter && params->unisonVoices>1;
        const bool crossNote=pairableFilter && params->playMode==0 && params->unisonVoices==1
            && count>0 && count<=256;
        std::array<SynthVoice::DeferredFilter,2> deferred;
        auto* pending=&deferred[0];
        auto* next=&deferred[1];
#endif
        for(int i=0;i<getNumVoices();++i)
        {
            auto* entry=getVoice(i);
            if(auto* voice=allVoicesAreSynth ? static_cast<SynthVoice*>(entry) : dynamic_cast<SynthVoice*>(entry))
            {
                if((primaryOnly && voice!=primary) || voice->getLifecyclePhase()==dsp::VoiceLifecycle::Phase::Idle)
                    continue;
                const int channel=std::max(1,voice->getCurrentlyPlayingChannel());
                voice->setPitchBendOffset(pitchBends[static_cast<size_t>(channel-1)].offset);
                voice->setRenderWorkspaceOrigin(nativeWorkspaceOrigin);
                voice->beginOutputObservation();
#if SYNTH1X_DIODE_PAIR
                // Skip idle slots once. Only stage oversampled audio if a partner follows.
                bool defer=crossNote;
                if(defer && voice->audioFactor>1 && !pending->voice)
                {
                    while(allVoicesAreSynth && i+1<getNumVoices()
                        && static_cast<SynthVoice*>(getVoice(i+1))->getLifecyclePhase()==dsp::VoiceLifecycle::Phase::Idle)
                        ++i;
                    defer=allVoicesAreSynth && i+1<getNumVoices();
                    next->highRate=pendingOscillator.data();
                }
                if(defer)
                {
                    // Complete each pair in this receiver span and keep its original mix order.
                    voice->renderOrDeferFilter(output,start,count,*pending,*next);
                    if(next->voice)
                    {
                        if(pending->voice)
                            SynthVoice::finishDeferredFilters(output,start,count,*pending,next);
                        else
                            std::swap(pending,next);
                    }
                }
                else if(usePairedFilter)voice->renderPairedFilterBlock(output,start,count);
                else
#endif
                voice->renderNextBlock(output,start,count);
                renderedSignal=renderedSignal || voice->didRenderSignal();
                effectClockActive=effectClockActive || voice->hasEffectClockInput();
            }
            else
            {
#if SYNTH1X_DIODE_PAIR
                if(pending->voice)SynthVoice::finishDeferredFilters(output,start,count,*pending);
#endif
                if(entry->isVoiceActive())renderedSignal=effectClockActive=true;
                if(!primaryOnly)entry->renderNextBlock(output,start,count);
            }
        }
#if SYNTH1X_DIODE_PAIR
        if(pending->voice)SynthVoice::finishDeferredFilters(output,start,count,*pending);
#endif
        renderedVoicesInRegion=renderedVoicesInRegion || renderedSignal;
        if(activeOutputSink)
            activeOutputSink(activeOutputContext,{
                .startSample=start,
                .numSamples=count,
                .inputSilent=!renderedSignal,
                .pauseEffectClock=!effectClockActive
            });
    }

    // Note admission is local to one MIDI timestamp. The render cursor owns the
    // boundaries and flushes this batch before advancing the audio clock.
    struct VoiceDispatcher::NoteBatch
    {
        VoiceDispatcher& owner;
        const bool batchMonoOns;
        int pendingCount=0;
        std::optional<audio::MidiMessage> pendingMonoOff;
        int pendingMonoOffPosition=0;

        explicit NoteBatch(VoiceDispatcher& dispatcher)
            : owner(dispatcher),
              batchMonoOns(owner.nativeOmniInput && owner.params && owner.params->playMode!=0 &&
                           !owner.params->arpeggiator.enabled)
        {}

        void flush()
        {
            flushNoteOns();
            flushMonoOff();
        }

        void dispatch(const audio::MidiMessage& message,int position)
        {
            const audio::ScopedValueSetter<bool> generated(owner.dispatchingArpeggiator,true);
            if(owner.params!=nullptr && owner.params->playMode==0)
            {
                const int channel=message.getChannel(),note=message.getNoteNumber();
                if(message.isNoteOn())
                {
                    owner.rememberKeyDown(channel,note,message.getFloatVelocity());
                    queueNoteOn(message);
                    return;
                }
                if(message.isNoteOff() && !owner.sustainDown[static_cast<size_t>(channel-1)])removePendingKey(channel,note);
                if(message.isAllNotesOff() || message.isAllSoundOff())removePendingKey(channel,-1);
            }
            if(batchMonoOns && owner.params->playMode==1 && !message.isNoteOff())flushMonoOff();
            if(batchMonoOns && !pendingMonoOff)
            {
                const int channel=message.getChannel();
                if(message.isNoteOn())
                {
                    queueNoteOn(message);
                    return;
                }
                if(message.isNoteOff() && !owner.sustainDown[static_cast<size_t>(channel-1)]
                    && removePendingKey(channel,message.getNoteNumber()))
                {
                    owner.handleMidiEvent(message);
                    return;
                }
                if(message.isAllNotesOff() || message.isAllSoundOff())removePendingKey(channel,-1);
                flushNoteOns();
            }
            if(pendingMonoOff && resolveMonoOff(message,position))return;

            // Random ARP emits Off before On even at full gate. Preserve the
            // overlap for Mono Auto Glide when the next note shares this frame.
            const bool monoArpAutoGlide=owner.params!=nullptr && owner.params->playMode==1
                && owner.params->portamentoAuto && owner.params->sourcePortamentoDial>0.0f
                && owner.params->arpeggiator.enabled && owner.params->arpeggiator.type==4
                && owner.params->arpeggiator.gate==127;
            if(message.isNoteOff() && owner.params!=nullptr && (owner.params->playMode==2 || monoArpAutoGlide
                || (batchMonoOns && !owner.sustainDown[static_cast<size_t>(message.getChannel()-1)])))
            {
                pendingMonoOff=message;pendingMonoOffPosition=position;return;
            }
            owner.handleMidiEvent (message);
        }

    private:
        bool removePendingKey(int channel,int note)
        {
            const int previousCount=pendingCount;
            for(int i=0;i<pendingCount;)
            {
                if(owner.pendingNoteOns[i].getChannel()==channel && (note<0 || owner.pendingNoteOns[i].getNoteNumber()==note))
                {
                    for(int j=i+1;j<pendingCount;++j)owner.pendingNoteOns[j-1]=owner.pendingNoteOns[j];
                    --pendingCount;
                }
                else ++i;
            }
            return pendingCount!=previousCount;
        }

        void queueNoteOn(const audio::MidiMessage& message)
        {
            removePendingKey(message.getChannel(),message.getNoteNumber());
            owner.pendingNoteOns[pendingCount++]=message;
        }

        void flushNoteOns()
        {
            if(pendingCount==0)return;
            const audio::ScopedValueSetter<bool> generated(owner.dispatchingArpeggiator,true);
            if(batchMonoOns)
            {
                // The native keyboard remembers every key, then assigns only
                // the latest one. Pending keys cannot become glide origins.
                const auto& latest=owner.pendingNoteOns[pendingCount-1];
                const int channel=latest.getChannel();
                const bool overlapping=owner.hasHeldKey(channel);
                for(int i=0;i<pendingCount;++i)
                {
                    const auto& message=owner.pendingNoteOns[i];
                    owner.rememberKeyDown(channel,message.getNoteNumber(),message.getFloatVelocity());
                }
                owner.startMonoNote(channel,latest.getNoteNumber(),latest.getFloatVelocity(),overlapping);
                pendingCount=0;
                return;
            }
            const int physical=owner.params!=nullptr ? std::clamp(owner.params->polyphony,1,32) : 32;
            // The keyboard limit counts pending keys. Each admitted key then
            // claims its Unison cores, which can reuse slots earlier keys claimed.
            const int count=std::min(pendingCount,physical);
            for(int i=0;i<count;++i)
            {
                const auto& message=owner.pendingNoteOns[pendingCount-1-i];
                const int channel=message.getChannel(),note=message.getNoteNumber();
                owner.VoiceBank::noteOn(channel,note,message.getFloatVelocity());
                if(!owner.physicalKeys[static_cast<size_t>(channel-1)][note])
                    owner.VoiceBank::noteOff(channel,note,0,true);
            }
            pendingCount=0;
        }

        void flushMonoOff()
        {
            if(!pendingMonoOff)return;
            const audio::ScopedValueSetter<bool> generated(owner.dispatchingArpeggiator,true);
            owner.handleMidiEvent(*pendingMonoOff);pendingMonoOff.reset();
        }

        // Return true if resolving a deferred release consumed this event too.
        bool resolveMonoOff(const audio::MidiMessage& message,int position)
        {
            if(batchMonoOns && message.isNoteOff()
                && message.getChannel()==pendingMonoOff->getChannel()
                && !owner.sustainDown[static_cast<size_t>(message.getChannel()-1)])
            {
                const auto* voice=owner.soundingMonoVoice(message.getChannel());
                if(voice!=nullptr && voice->getCurrentlyPlayingNote()==pendingMonoOff->getNoteNumber())
                {
                    // Remove the other released keys before deciding whether
                    // to resume a held key or release the sounding voice.
                    if(message.getNoteNumber()!=pendingMonoOff->getNoteNumber())owner.handleMidiEvent(message);
                    return true;
                }
            }
            if(message.isNoteOn() && position==pendingMonoOffPosition
                && message.getChannel()==pendingMonoOff->getChannel())
            {
                // Keep the held-note overlap through assignment so
                // legato retains the envelope and Mono Auto Glide can
                // see the preceding full-gate ARP note.
                owner.handleMidiEvent(message);
                if(message.getNoteNumber()!=pendingMonoOff->getNoteNumber())owner.handleMidiEvent(*pendingMonoOff);
                pendingMonoOff.reset();return true;
            }
            if(message.isNoteOnOrOff() || message.isAllNotesOff() || message.isAllSoundOff())flushMonoOff();
            return false;
        }
    };

    void VoiceDispatcher::renderRegion (::synth1x::audio::AudioBuffer<float>& output,
                                               const ::synth1x::audio::MidiBuffer& midi,
                                               int startSample, int numSamples,
                                               void* outputContext,OutputSink outputSink)
    {
        // Internal chunks handle only MIDI events inside this half-open region.
        // Later callbacks retain ownership of trailing events.
        const ::synth1x::audio::ScopedValueSetter<void*> context(activeOutputContext,outputContext);
        const ::synth1x::audio::ScopedValueSetter<OutputSink> sink(activeOutputSink,outputSink);
        renderedVoicesInRegion=false;
        if (corePool != nullptr && params != nullptr) corePool->limitCapacity(params->playMode!=0 ? params->unisonVoices : params->polyphony);
        const int voiceLimit = corePool != nullptr && params != nullptr && params->playMode == 0
            ? getNumVoices() : logicalVoiceLimit (params, getNumVoices());
        for (int i = voiceLimit; i < getNumVoices(); ++i)
            if (auto* voice = getVoice (i); voice->isVoiceActive()) stopVoice (voice, 0.0f, false);
        const int endSample = startSample + numSamples;
        int cursor = startSample;
        nativeWorkspaceOrigin=startSample;
        auto inputBoundary=midi.findNextSamplePosition(startSample);
        NoteBatch notes(*this);
        // Silent arp boundaries use the same render partition as MIDI events.
        const auto renderUntil=[&](int position) {
            if(position>cursor)
            {
                notes.flush();
                renderVoicesWithLfos(output,cursor,position-cursor);
            }
            cursor=position;
            // The native VST bridge reuses its aligned workspace for each
            // input-MIDI region; internal arp boundaries keep advancing it.
            while(inputBoundary!=midi.cend() && (*inputBoundary).samplePosition<position)++inputBoundary;
            if(inputBoundary!=midi.cend() && (*inputBoundary).samplePosition==position)nativeWorkspaceOrigin=position;
        };
        const ArpeggiatorSettings defaultSettings {};
        arpeggiator.process (midi, startSample, numSamples,
                             params != nullptr ? params->arpeggiator : defaultSettings,
                             params != nullptr ? params->hostBpm : 120.0f,
                             [&](const ::synth1x::audio::MidiMessage& message, int position)
        {
            renderUntil(position);
            notes.dispatch(message,position);
        },renderUntil,[&](const ::synth1x::audio::MidiMessage& message,int position) {
            if(message.isController() || message.isPitchWheel())renderUntil(position);
            if(message.isNoteOnOrOff() || message.isAllNotesOff() || message.isAllSoundOff()
                || (message.isController() && message.getControllerNumber()==64))
            {
                // Native key sync belongs to the upstream keyboard, not the
                // generated ARP gate. Preserve exact input-event boundaries.
                renderUntil(position);trackLfoKey(message);
            }
        },nativeOmniInput);
        notes.flush();
        if (cursor < endSample) renderVoicesWithLfos (output, cursor, endSample - cursor);
    }

}
