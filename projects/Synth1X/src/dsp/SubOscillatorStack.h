#pragma once
#include "WaveTableRead.h"
#include <algorithm>
#include <cstdint>

namespace synth1x::dsp
{
    struct SubOscillatorStack
    {
        // Win64 0x2943b, followed by 0x3e540. Preserve the serialized knob.
        static float level(int dial) noexcept
        {
            return static_cast<float>(std::clamp(dial,0,127)*4)/127.0f;
        }
        static float denominator(float level,float mix) noexcept
        {
            return (level+1.0f)*(1.0f-mix)+mix;
        }
        static float normalizer(float level,float mix) noexcept
        {
            return 1.0f/denominator(level,mix);
        }
        // Kernels share OSC1's full accumulator. Bit 27 is significant below.
        static uint32_t readPhase(uint32_t phase,bool down) noexcept
        {
            return down ? phase >> 1 : phase;
        }
    };
}
