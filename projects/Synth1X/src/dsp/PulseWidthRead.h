#pragma once
#include <algorithm>
#include <cstdint>

namespace synth1x::dsp
{
    // Read the same pulse-offset coordinate for integral and fractional widths.
    // The caller retains its phase lookup, normalization and lane summation rules.
    struct PulseWidthRead
    {
        struct Coordinate
        {
            uint32_t low;
            float fraction;

            template<class Sample> float at(Sample sample) const noexcept
            {
                const float first=sample(low),second=sample(low+1);
                return first+(second-first)*fraction;
            }
        };

        static Coordinate prepare(float bins) noexcept
        {
            bins=std::clamp(bins,10.0f,2037.0f);
            const auto low=static_cast<uint32_t>(bins);
            return {low,bins-low};
        }

        template<class Sample> static float interpolate(float bins,Sample sample) noexcept
        {
            return prepare(bins).at(sample);
        }
    };
}
