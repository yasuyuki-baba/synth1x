#pragma once
#include <algorithm>
#include <cmath>

namespace synth1x::dsp
{
    // Decay and release advance from the preceding boundary even when a render
    // span crosses it. Both amplitude stages use half the new boundary as the step.
    inline void advanceAmplitudeResolution(int duration, int& boundary, int& step) noexcept
    {
        if      (boundary >= duration / 2)  boundary = duration;
        else if (boundary >= duration / 3)  boundary = duration / 2;
        else if (boundary >= duration / 4)  boundary = duration / 3;
        else if (boundary >= duration / 10) boundary = duration / 4;
        else if (boundary >= duration / 20) boundary = duration / 10;
        else                                boundary = duration / 20;
        step = std::max(1, boundary / 2);
    }

    // These are quantized control knots, not audio sample storage. Evaluate the
    // compatible word before interpolating fractional levels in Float32.
    inline float exponentialEnvelopeKnot(int range,int remainingFrames,int duration) noexcept
    {
        const float remaining=static_cast<float>(remainingFrames)*(1.0f/static_cast<float>(std::max(1,duration)));
        const float curve=std::exp((remaining-1.0f)*8.0f)*remaining;
        return std::trunc(curve*static_cast<float>(range));
    }
    inline float linearEnvelopeKnot(int range,int elapsed,int duration) noexcept
    {
        const float slope=static_cast<float>(range)*(1.0f/static_cast<float>(std::max(1,duration)));
        return std::trunc(static_cast<float>(elapsed)*slope);
    }
}
