#pragma once
#include <cstdint>

namespace synth1x::dsp
{
    namespace WaveTableRead
    {
        constexpr uint32_t phaseStep = 1u << 16;
        constexpr uint32_t indexMask = 2047u;

        constexpr uint32_t index(uint32_t phase) noexcept
        {
            return (phase >> 16) & indexMask;
        }

        // The native sub path scales after multiplying the table delta.
        enum class FractionScale { beforeMultiply, afterMultiply };

        template<FractionScale scale = FractionScale::beforeMultiply>
        inline float linear(const float* table, uint32_t phase) noexcept
        {
            const uint32_t i = index(phase);
            const float first = table[i];
            const float delta = table[(i + 1) & indexMask] - first;
            const float fractionWord = static_cast<float>(phase & (phaseStep - 1));
            constexpr float unit = 1.0f / phaseStep;
            if constexpr (scale == FractionScale::afterMultiply)
                return (delta * fractionWord) * unit + first;
            return first + delta * (fractionWord * unit);
        }
    }
}
