#pragma once
#include "../RenderControls.h"
#include "../midi/ControllerChoices.h"
#include "../patch/Synth1EnvelopeTime.h"
#include "../patch/Synth1Tuning.h"
#include "../dsp/SubOscillatorStack.h"
#include "../dsp/StereoBalance.h"
#include "../dsp/Portamento.h"
#include "FilterParameterMapping.h"

namespace synth1x::render
{
    // Native MIDI destinations use modern dials. This adapter changes render
    // controls only; it never edits source files, APVTS or saved patch metadata.
    inline bool applyControllerDial(RenderControls& p,int destination,int dial)
    {
        const float unit=static_cast<float>(dial)/127.0f;
        using Destination = Synth1MidiControlDestination;
        switch (static_cast<Destination>(destination))
        {
            case Destination::osc2Pitch: p.osc2PitchSemis = static_cast<float>(coarseTuneSemitones(dial)); return true;
            case Destination::oscMix: p.oscMix = unit; return true;
            case Destination::oscPulseWidth: p.pulseWidth = unit; return true;
            case Destination::oscEnvAmount: p.modEnv.amountDial = dial; return true;
            case Destination::oscEnvAttack: p.modEnv.attackDial = dial; return true;
            case Destination::oscEnvDecay: p.modEnv.decayDial = dial; return true;
            case Destination::filterAttack: p.filterEnv.attackSec = envelopeAttackSeconds(dial); return true;
            case Destination::filterDecay: p.filterEnv.decaySec = envelopeDecayReleaseSeconds(dial); return true;
            case Destination::filterSustain: p.filterEnv.sustain = filterSustainForDial(static_cast<float>(dial)); return true;
            case Destination::filterRelease: p.filterEnv.releaseSec = envelopeDecayReleaseSeconds(dial); return true;
            case Destination::filterFreq:
                p.cutoffIndex = unit*1023.0f;
                p.filterCutoffAdjustment = 0;
                return true;
            case Destination::filterResonance: p.resonanceNorm = unit; return true;
            case Destination::filterAmount: p.filterEnvAmount = (dial-63.0f)/64.0f; return true;
            case Destination::filterKeyTrack: p.filterKeyTrackNorm = unit; return true;
            case Destination::filterSaturation: p.filterSaturation = unit; return true;
            case Destination::ampAttack: p.ampAttackSec = envelopeAttackSeconds(dial); return true;
            case Destination::ampDecay: p.ampDecaySec = envelopeDecayReleaseSeconds(dial); return true;
            case Destination::ampSustain: p.ampSustain = ampSustainLevel(dial); return true;
            case Destination::ampRelease: p.ampReleaseSec = envelopeDecayReleaseSeconds(dial); return true;
            case Destination::ampGain: p.ampGainMultiplier = unit; return true;
            case Destination::arpGate: p.arpeggiator.gate = dial; return true;
            case Destination::delayTime: p.delay.time = unit; return true;
            case Destination::delayFeedback: p.delay.feedback = unit; return true;
            case Destination::delayDryWet: p.delay.level = unit; return true;
            case Destination::portamentoTime: p.sourcePortamentoDial = dial; return true;
            case Destination::lfo1Speed: p.lfo1.speed = unit; return true;
            case Destination::lfo1Depth: p.lfo1.amount = unit; return true;
            case Destination::osc1Fm: p.osc1FmAmount = unit; return true;
            case Destination::lfo2Speed: p.lfo2.speed = unit; return true;
            case Destination::lfo2Depth: p.lfo2.amount = unit; return true;
            case Destination::chorusTime: p.chorus.time = unit; return true;
            case Destination::chorusDepth: p.chorus.depth = unit; return true;
            case Destination::chorusRate: p.chorus.rate = unit; return true;
            case Destination::chorusFeedback: p.chorus.feedback = unit; return true;
            case Destination::chorusLevel: p.chorus.level = unit; return true;
            case Destination::eqTone: p.eq.tone = unit; return true;
            case Destination::eqFreq: p.eq.freq = unit; return true;
            case Destination::eqLevel: p.eq.level = unit; return true;
            case Destination::eqQ: p.eq.q = unit; return true;
            case Destination::unisonDetune: p.unisonDetune = unit; return true;
            case Destination::osc1Detune: p.osc1StackDial = dial; return true;
            case Destination::effectControl1: p.nativeMultiEffectDials[0] = p.nativePhaserDepth = dial; return true;
            case Destination::effectControl2: p.nativeMultiEffectDials[1] = p.nativePhaserRate = dial; return true;
            case Destination::effectOutput: p.nativeMultiEffectDials[2] = p.nativePhaserFeedback = dial; return true;
            case Destination::delaySpread: p.delay.spread = unit; return true;
            case Destination::unisonSpread: p.unisonPan = (dial-64.0f)*(1.0f/64.0f); return true;
            case Destination::unisonPitch: p.unisonPitchDial = dial; return true;
            case Destination::pan: p.pan = dsp::StereoBalance::panFromDial(dial); return true;
            case Destination::oscPhaseShift: p.oscillatorPhaseDial = dial; return true;
            case Destination::unisonPhaseShift: p.unisonPhaseDial = dial; return true;
            case Destination::osc1SubLevel: p.subOscGain = dsp::SubOscillatorStack::level(dial); return true;
            case Destination::delayTone: p.delay.tone = unit; return true;
            case Destination::none: return false;
        }
        return false;
    }
}
