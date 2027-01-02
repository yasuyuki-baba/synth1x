#pragma once
#include <algorithm>
#include <cstdint>

namespace synth1x::dsp
{
    // Read the same pulse-offset coordinate for integral and fractional widths.
    // The caller supplies table reads and retains its lane summation order.
    struct PulseWidthRead
    {
        struct Coordinate
        {
            uint32_t low;
            float fraction;

            // An audible fine table has 2^bits samples per native width bin.
            template<unsigned bits>
            Coordinate onGrid() const noexcept
            {
                if constexpr(bits==0)return *this;
                const float offset=fraction*(1u<<bits);
                const auto whole=static_cast<uint32_t>(offset);
                return {(low<<bits)+whole,offset-whole};
            }

            // Ordinary oscillators halve each saw difference before blending.
            // Stack applies its gain after summing all lanes.
            template<bool halfAmplitude,bool skipIntegral=halfAmplitude,class Read>
            float fromSaw(float origin,Read shifted) const noexcept
            {
                return at<skipIntegral>([&](uint32_t offset) {
                    const float value=origin-shifted(offset);
                    if constexpr(halfAmplitude)return .5f*value;
                    return value;
                });
            }

            template<bool skipIntegral=false,class Sample> float at(Sample sample) const noexcept
            {
                const float first=sample(low);
                if constexpr(skipIntegral)
                    if(fraction==0.0f && first!=0.0f)return first;
                return first+(sample(low+1)-first)*fraction;
            }
        };

        static Coordinate prepare(float bins) noexcept
        {
            bins=std::clamp(bins,10.0f,2037.0f);
            // This bounded conversion can use packed signed instructions.
            const auto low=static_cast<int>(bins);
            return {static_cast<uint32_t>(low),bins-low};
        }

        // The last substep lands on the exact mapped end width.
        static void prepareRamp(Coordinate* widths,int factor,float start,float end) noexcept
        {
            const float delta=(end-start)/factor;
            for(int i=0;i<factor;++i)widths[i]=prepare(end-(factor-1-i)*delta);
        }

        template<class Sample> static float interpolate(float bins,Sample sample) noexcept
        {
            return prepare(bins).at(sample);
        }
    };
}
