#pragma once
#include <cstdint>

namespace synth1x::dsp
{
    namespace WaveTableRead
    {
        constexpr uint32_t phaseStep = 1u << 16;
        template<unsigned extraBits>
        constexpr uint32_t indexMask = (2048u << extraBits)-1;

        template<unsigned extraBits=0>
        constexpr uint32_t index(uint32_t phase) noexcept
        {
            return (phase >> (16-extraBits)) & indexMask<extraBits>;
        }

        template<unsigned extraBits>
        constexpr uint32_t nearestIndex(uint32_t phase) noexcept
        {
            return index<extraBits>(phase + (phaseStep >> (extraBits+1)));
        }

        // The native sub path scales after multiplying the table delta.
        enum class FractionScale { beforeMultiply, afterMultiply };

        template<FractionScale scale = FractionScale::beforeMultiply, unsigned extraBits=0>
        inline float linear(const float* table, uint32_t phase) noexcept
        {
            constexpr auto step = phaseStep >> extraBits;
            const uint32_t i = index<extraBits>(phase);
            const float first = table[i];
            const float delta = table[(i + 1) & indexMask<extraBits>] - first;
            const float fractionWord = static_cast<float>(phase & (step - 1));
            constexpr float unit = 1.0f / step;
            if constexpr (scale == FractionScale::afterMultiply)
                return (delta * fractionWord) * unit + first;
            return first + delta * (fractionWord * unit);
        }
    }
}
