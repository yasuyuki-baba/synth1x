#pragma once
#include "OscillatorConstants.h"

namespace synth1x::dsp::StackTableData
{
    inline constexpr unsigned extraPhaseBits = 3;
    inline constexpr auto nativeLength = oscillatorSine.size();
    inline constexpr auto nativeBandSamples = nativeLength * oscillatorBorders.size();
    inline constexpr auto length = nativeLength << extraPhaseBits;
    inline constexpr auto bandSamples = length * oscillatorBorders.size();
    extern const float saw[bandSamples], square[bandSamples], triangle[bandSamples], sine[length];
    extern const float nativeSaw[nativeBandSamples], nativeSquare[nativeBandSamples],
                       nativeTriangle[nativeBandSamples], nativeSine[nativeLength];
}
