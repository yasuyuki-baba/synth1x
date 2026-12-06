#pragma once
#include "OscillatorConstants.h"

namespace synth1x::dsp::StackTableData
{
    inline constexpr unsigned extraPhaseBits = 3;
    inline constexpr unsigned length = 2048u << extraPhaseBits;
    inline constexpr auto bandSamples = length * oscillatorBorders.size();
    extern const float saw[bandSamples], square[bandSamples], triangle[bandSamples], sine[length];
}
