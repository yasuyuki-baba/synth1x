#pragma once
#include <array>
#include "PulseWidthRead.h"
#include "OversamplingSettings.h"

namespace synth1x::dsp
{
    // Engine-owned, prepared storage. Voices only read it during rendering.
    struct LfoBlock
    {
        int frameCapacity {256};
        std::array<std::array<bool,256>,2> sineAmplitudeMute {};
        int startSample = 0;
        std::array<std::array<float,256>,2> controls {};
        std::array<std::array<int,256>,2> controlRemaining {};
        // Keep pitch separate per slot. OSC2 can receive either or both.
        std::array<bool,2> pitchProjected {};
        std::array<std::array<float,256>,2> pitchMidpoints {};
        // Each amplitude slot attenuates the VCA independently.
        std::array<bool,2> ampProjected {};
        std::array<std::array<float,512>,2> ampEndpoints {};
        // Summed start/end pairs for the latest renderSpan, read by its voices.
        bool filterProjectionActive {};
        std::array<float,512> filterEndpoints {};
        bool pulseProjectionActive {};
        std::array<float,512> pulseEndpoints {};
        // Prepared once for all voices when only shared LFOs move the width.
        // A zero stride means that no widths are published for the span.
        int sharedPulseFactor {};
        std::array<PulseWidthRead::Coordinate,256*OversamplingSettings::factors.back()> pulseWidths;
    };

}
