#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace synth1x::editor
{
// One repeatable C4 at 48 kHz, before the filter and amplifier. The first
// four dials also drive the individual source sketches.
struct OscillatorPreview
{
    static constexpr std::array parameters{0,1,96,8,5,45,6,7,76,95,97,2,3,4,9,72,91};
    using Values=std::array<float,parameters.size()>;
    static constexpr int steps=512;
    using Trace=std::array<float,steps+1>;
    Trace samples,direct{};
    std::array<bool,steps+1> resets{};
    std::array<bool,3> sourceActive{};
    float peak{},directPeak{},balance{};
    bool fmActive{},syncActive{},ringActive{},showDirect{};

    explicit OscillatorPreview(const Values& values);
};

// Ideal shapes in cycles, before tuning, modulation and mixing. The selectors
// use patch values, including different wave orders for OSC, SUB and LFO.
inline float wavePreview(int parameter,int selection,float phase,float pulseWidth=64.f)
{
    const int cycle=static_cast<int>(std::floor(phase));
    const float t=phase-cycle;
    const auto sine=[&] {return std::sin(2.f*std::numbers::pi_v<float>*t);};
    const float saw=1.f-2.f*t;
    const float square=t<.5f ? 1.f : -1.f;
    // Each preview position always gives the same example, independently of
    // redrawing, note activity and the synthesizer's random streams.
    const auto example=[](int position) {
        const auto x=(static_cast<std::uint32_t>(position)+1u)*0x45d9f3bu;
        return float(((x^(x>>16))*0x45d9f3bu)>>16)/32767.5f-1.f;
    };
    if(parameter==42 || parameter==47)
    {
        switch(selection)
        {
            case 0: return saw;
            case 1: return 1.f-4.f*std::abs(t-.5f);
            case 2: return square;
            case 3: return example(cycle);
            case 4: return std::lerp(example(cycle),example(cycle+1),t);
            default: return sine();
        }
    }

    // The oscillator triangle starts at its rising zero crossing.
    const float triangle=t<.25f ? 4.f*t : t<.75f ? 2.f-4.f*t : 4.f*t-4.f;
    if(parameter==96)
    {
        switch(selection)
        {
            case 1: return triangle;
            case 2: return saw;
            case 3: return square;
            default: return sine();
        }
    }
    if(parameter==1 && selection==4)
        return example(static_cast<int>(phase*64.f));
    if(selection==2)
    {
        // A forward offset between two falling saws sets the low pulse length.
        const float width=.5f*std::clamp(pulseWidth/127.f,.01f,1.f);
        return t<1.f-width ? 1.f : -1.f;
    }
    if(selection==3) return triangle;
    return selection==1 || parameter==1 ? saw : sine();
}
}
