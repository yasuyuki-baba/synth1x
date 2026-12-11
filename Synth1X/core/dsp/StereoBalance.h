#pragma once
#include <algorithm>

namespace synth1x::dsp
{
    // Static balance keeps unity on the nearer channel. Callers retain their
    // placement and multiplication order; this does not move gain across DSP.
    struct StereoBalance
    {
        float left {},right {};
        static float panFromDial(float dial) noexcept
        { return (dial-64.0f)/(dial>=64.0f ? 63.0f : 64.0f); }

        static StereoBalance gains(float pan) noexcept
        { return {std::clamp(1.0f-pan,0.0f,1.0f),std::clamp(1.0f+pan,0.0f,1.0f)}; }
    };
}
