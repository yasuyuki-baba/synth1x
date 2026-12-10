#pragma once
#include <array>

namespace synth1x::dsp
{
struct OversamplingSettings
{
    static constexpr std::array<int,5> factors {1,2,4,8,16};
    static constexpr bool valid(int factor) noexcept
    { for(int value:factors)if(value==factor)return true;return false; }
    // A 65-tap half-band decimator at each power-of-two stage.
    static constexpr int decimationLatency(int factor) noexcept
    { return factor==1 || !valid(factor) ? 0 : 32-32/factor; }
    static constexpr int extendedVoiceDelay = 8;
    static constexpr bool extendedVoiceDecimation(float hostRate) noexcept { return hostRate==44100.0f; }
    // Voice decimation plus the output drive's interpolation/decimation pair.
    static constexpr int latency(int factor,bool extendedVoice=false) noexcept
    {
        const int stageDelay=decimationLatency(factor);
        return 3*stageDelay+(stageDelay && extendedVoice ? extendedVoiceDelay : 0);
    }
};
}
