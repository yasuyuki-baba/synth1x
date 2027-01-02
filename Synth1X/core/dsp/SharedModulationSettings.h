#pragma once
#include "ModulationSettings.h"
#include <array>

namespace synth1x::dsp
{
    struct SharedModulationSettings
    {
        std::array<LfoSettings,2> lfos;
        float hostBpm {120};
        bool pitchReceiver {},filterReceiver {},pulseWidthReceiver {};
        bool midiRoutingLoadHistory {};
        std::array<int,4> midiRoutingControls {};
        // A pulse-width envelope requires each voice to map its own width.
        float sharedPulseWidth {-1.f};
        bool fmReceiver {};
    };
}
