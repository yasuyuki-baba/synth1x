#pragma once
#include <cstdint>
#include <cmath>

namespace synth1x::dsp
{
    // Common FM product correction; no coefficient filter or waveform policy.
    // Fractional audible increments accumulate independently of the Sync clock.
    class FmPhaseCorrection
    {
    public:
        struct Advance
        {
            uint32_t audibleOffset {},referenceOffset {},referenceBefore {},referenceAfter {};
        };
        void reset() noexcept { ready=false; }
        bool hasHistory() const noexcept { return ready; }
        // Sync follows the native phase until an external rebase.
        uint32_t referencePhase(uint32_t phase) const noexcept
        { return ready && phase==lastPhase ? reference : phase; }

        Advance advance(float depth,float source,uint32_t increment,uint32_t phase,bool enabled) noexcept
        {
            // An unmodulated oscillator with aligned clocks has no correction
            // to carry forward. The next FM sample can initialize from its phase.
            if(depth==0.0f && (!ready || phase!=lastPhase || (phaseCarry==0.0 && reference==phase)))
            {
                ready=false;
                return {0,0,phase,(phase+increment)&mask};
            }
            return advanceModulated(depth,source,increment,phase,enabled);
        }

    private:
        static constexpr uint32_t mask=0x07ffffffu;

        Advance advanceModulated(float depth,float source,uint32_t increment,uint32_t phase,bool enabled) noexcept
        {
            // Only the compatible Sync/noise reference retains the float product.
            const int32_t native=static_cast<int32_t>(static_cast<float>(depth)*static_cast<float>(source));
            if(!enabled)
            {
                ready=false;
                const auto offset=static_cast<uint32_t>(native);
                return {offset,offset,phase,(phase+increment+offset)&mask};
            }
            if(!ready || phase!=lastPhase)
            {
                ready=true;reference=phase;phaseCarry=0;
            }
            const float lower=std::floor(depth);
            const double fraction=depth-lower;
            double incrementWithCarry=native+phaseCarry;
            if(fraction!=0)
            {
                const auto first=static_cast<int32_t>(lower*source);
                const auto second=static_cast<int32_t>((lower+1.0f)*source);
                incrementWithCarry=first+(second-first)*fraction+phaseCarry;
            }
            const auto audible=static_cast<int32_t>(incrementWithCarry);
            phaseCarry=incrementWithCarry-audible;
            const uint32_t before=reference;
            // Sync/slave/noise follows the compatible online reference, separately
            // from the corrected audible oscillator phase. No recorded input.
            reference=(reference+increment+static_cast<uint32_t>(native))&mask;
            lastPhase=(phase+increment+static_cast<uint32_t>(audible))&mask;
            return {static_cast<uint32_t>(audible),static_cast<uint32_t>(native),before,reference};
        }

        bool ready {};
        uint32_t reference {},lastPhase {};
        double phaseCarry {};
    };
}
