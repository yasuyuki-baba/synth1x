#pragma once

#include <cstddef>
#include <optional>

enum class Synth1MidiControlSource {
    modWheel = 45057,
    breathControl = 45058,
    control3 = 45059,
    footControl = 45060,
    portamentoTime = 45061,
    dataEntry = 45062,
    volume = 45063,
    balance = 45064,
    control9 = 45065,
    pan = 45066,
    expression = 45067,
    aftertouch = 53248,
    pitchBend = 57344,
};

enum class Synth1MidiControlDestination {
    none = -1,
    osc2Pitch = 2,
    oscMix = 5,
    oscPulseWidth = 8,
    oscEnvAmount = 11,
    oscEnvAttack = 12,
    oscEnvDecay = 13,
    filterAttack = 15,
    filterDecay = 16,
    filterSustain = 17,
    filterRelease = 18,
    filterFreq = 19,
    filterResonance = 20,
    filterAmount = 21,
    filterKeyTrack = 22,
    filterSaturation = 23,
    ampAttack = 25,
    ampDecay = 26,
    ampSustain = 27,
    ampRelease = 28,
    ampGain = 29,
    arpGate = 34,
    delayTime = 35,
    delayFeedback = 36,
    delayDryWet = 37,
    portamentoTime = 39,
    lfo1Speed = 43,
    lfo1Depth = 44,
    osc1Fm = 45,
    lfo2Speed = 48,
    lfo2Depth = 49,
    chorusTime = 52,
    chorusDepth = 53,
    chorusRate = 54,
    chorusFeedback = 55,
    chorusLevel = 56,
    eqTone = 60,
    eqFreq = 61,
    eqLevel = 62,
    eqQ = 63,
    unisonDetune = 75,
    osc1Detune = 76,
    effectControl1 = 79,
    effectControl2 = 80,
    effectOutput = 81,
    delaySpread = 83,
    unisonSpread = 84,
    unisonPitch = 85,
    pan = 90,
    oscPhaseShift = 91,
    unisonPhaseShift = 92,
    osc1SubLevel = 95,
    delayTone = 98,
};

namespace synth1x::midi {

template<class Id>
struct MidiRouteChoice {
    Id id;
    const char* label;
    const char* group = nullptr;
};

// SY1 stores the enum values. The editor presents them in native menu order.
inline constexpr MidiRouteChoice<Synth1MidiControlSource> midiSources[] {
    {Synth1MidiControlSource::modWheel, "CC1 - Mod Wheel"},
    {Synth1MidiControlSource::breathControl, "CC2 - Breath"},
    {Synth1MidiControlSource::control3, "CC3"},
    {Synth1MidiControlSource::footControl, "CC4 - Foot Controller"},
    {Synth1MidiControlSource::portamentoTime, "CC5 - Portamento Time"},
    {Synth1MidiControlSource::dataEntry, "CC6 - Data Entry"},
    {Synth1MidiControlSource::volume, "CC7 - Volume"},
    {Synth1MidiControlSource::balance, "CC8 - Balance"},
    {Synth1MidiControlSource::control9, "CC9"},
    {Synth1MidiControlSource::pan, "CC10 - Pan"},
    {Synth1MidiControlSource::expression, "CC11 - Expression"},
    {Synth1MidiControlSource::aftertouch, "Channel Aftertouch"},
    {Synth1MidiControlSource::pitchBend, "Pitch Bend"},
};

inline constexpr MidiRouteChoice<Synth1MidiControlDestination> midiDestinations[] {
    {Synth1MidiControlDestination::none, "None"},
    {Synth1MidiControlDestination::osc1Detune, "OSC1 Detune", "Oscillators"},
    {Synth1MidiControlDestination::osc1Fm, "OSC1 FM", "Oscillators"},
    {Synth1MidiControlDestination::osc1SubLevel, "Sub Level", "Oscillators"},
    {Synth1MidiControlDestination::osc2Pitch, "OSC2 Pitch", "Oscillators"},
    {Synth1MidiControlDestination::oscEnvAttack, "Mod Env Attack", "Oscillators"},
    {Synth1MidiControlDestination::oscEnvDecay, "Mod Env Decay", "Oscillators"},
    {Synth1MidiControlDestination::oscEnvAmount, "Mod Env Amount", "Oscillators"},
    {Synth1MidiControlDestination::oscMix, "Oscillator Mix", "Oscillators"},
    {Synth1MidiControlDestination::oscPulseWidth, "Pulse Width", "Oscillators"},
    {Synth1MidiControlDestination::oscPhaseShift, "Oscillator Phase", "Oscillators"},
    {Synth1MidiControlDestination::filterAttack, "Filter Attack", "Filter"},
    {Synth1MidiControlDestination::filterDecay, "Filter Decay", "Filter"},
    {Synth1MidiControlDestination::filterSustain, "Filter Sustain", "Filter"},
    {Synth1MidiControlDestination::filterRelease, "Filter Release", "Filter"},
    {Synth1MidiControlDestination::filterFreq, "Filter Cutoff", "Filter"},
    {Synth1MidiControlDestination::filterResonance, "Filter Resonance", "Filter"},
    {Synth1MidiControlDestination::filterAmount, "Filter Env Depth", "Filter"},
    {Synth1MidiControlDestination::filterSaturation, "Filter Drive", "Filter"},
    {Synth1MidiControlDestination::filterKeyTrack, "Filter Key Track", "Filter"},
    {Synth1MidiControlDestination::ampAttack, "Amp Attack", "Amplifier"},
    {Synth1MidiControlDestination::ampDecay, "Amp Decay", "Amplifier"},
    {Synth1MidiControlDestination::ampSustain, "Amp Sustain", "Amplifier"},
    {Synth1MidiControlDestination::ampRelease, "Amp Release", "Amplifier"},
    {Synth1MidiControlDestination::ampGain, "Amp Level", "Amplifier"},
    {Synth1MidiControlDestination::effectControl1, "Effect Control 1", "Effect"},
    {Synth1MidiControlDestination::effectControl2, "Effect Control 2", "Effect"},
    {Synth1MidiControlDestination::effectOutput, "Effect Output", "Effect"},
    {Synth1MidiControlDestination::eqFreq, "EQ Frequency", "EQ"},
    {Synth1MidiControlDestination::eqLevel, "EQ Level", "EQ"},
    {Synth1MidiControlDestination::eqQ, "EQ Q", "EQ"},
    {Synth1MidiControlDestination::eqTone, "EQ Tone", "EQ"},
    {Synth1MidiControlDestination::pan, "Pan", "Output"},
    {Synth1MidiControlDestination::delayTime, "Delay Time", "Delay"},
    {Synth1MidiControlDestination::delaySpread, "Delay Spread", "Delay"},
    {Synth1MidiControlDestination::delayFeedback, "Delay Feedback", "Delay"},
    {Synth1MidiControlDestination::delayTone, "Delay Tone", "Delay"},
    {Synth1MidiControlDestination::delayDryWet, "Delay Mix", "Delay"},
    {Synth1MidiControlDestination::chorusTime, "Chorus Time", "Chorus"},
    {Synth1MidiControlDestination::chorusDepth, "Chorus Depth", "Chorus"},
    {Synth1MidiControlDestination::chorusRate, "Chorus Rate", "Chorus"},
    {Synth1MidiControlDestination::chorusFeedback, "Chorus Feedback", "Chorus"},
    {Synth1MidiControlDestination::chorusLevel, "Chorus Level", "Chorus"},
    {Synth1MidiControlDestination::portamentoTime, "Glide Time", "Voice"},
    {Synth1MidiControlDestination::unisonDetune, "Unison Detune", "Voice"},
    {Synth1MidiControlDestination::unisonPhaseShift, "Unison Phase", "Voice"},
    {Synth1MidiControlDestination::unisonSpread, "Unison Spread", "Voice"},
    {Synth1MidiControlDestination::unisonPitch, "Unison Pitch", "Voice"},
    {Synth1MidiControlDestination::arpGate, "Arp Gate", "Arpeggiator"},
    {Synth1MidiControlDestination::lfo1Speed, "LFO1 Rate", "LFO"},
    {Synth1MidiControlDestination::lfo1Depth, "LFO1 Amount", "LFO"},
    {Synth1MidiControlDestination::lfo2Speed, "LFO2 Rate", "LFO"},
    {Synth1MidiControlDestination::lfo2Depth, "LFO2 Amount", "LFO"},
};

template<class Id, std::size_t N>
constexpr std::optional<Id> findMidiRouteId(const MidiRouteChoice<Id> (&choices)[N], int word) noexcept {
    for (const auto& choice : choices) {
        if (static_cast<int>(choice.id) == word) return choice.id;
    }
    return std::nullopt;
}

} // namespace synth1x::midi
