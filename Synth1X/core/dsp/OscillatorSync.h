#pragma once
#include <cstdint>
#include <utility>
#include <optional>

namespace synth1x::dsp
{
    struct OscillatorSync
    {
        static constexpr uint32_t phaseMask=0x07ffffffu;

        struct SlaveFrame
        {
            uint32_t start,resetOrigin;
            int resetStep;

            uint32_t phaseAt(int step,uint32_t offset) const noexcept
            {
                return (step<resetStep ? start : resetOrigin)+offset;
            }
        };

        class OversampledSlave
        {
        public:
            void reset() noexcept { nextPhase.reset(); }

            SlaveFrame prepare(bool enabled,int steps,uint32_t masterStart,uint32_t masterEnd,
                               uint32_t masterIncrement,uint32_t slaveStart,uint32_t slaveIncrement) noexcept
            {
                SlaveFrame frame{slaveStart,0,steps};
                if(!enabled || masterIncrement==0)
                {
                    reset();
                    return frame;
                }
                frame.start=nextPhase.value_or(slaveStart);
                if(masterEnd<masterStart)
                {
                    const auto distance=(phaseMask+1u)-masterStart;
                    frame.resetStep=static_cast<int>((uint64_t(distance)*steps+masterIncrement-1)/masterIncrement);
                    const auto end=static_cast<uint32_t>(uint64_t(masterIncrement-distance)*slaveIncrement/masterIncrement);
                    // The offset passed to phaseAt is measured from the host frame start.
                    frame.resetOrigin=end-slaveIncrement;
                    nextPhase=end;
                }
                else nextPhase=frame.start+slaveIncrement;
                return frame;
            }
        private:
            std::optional<uint32_t> nextPhase;
        };

        // Native ordinary Sync advances the master before testing its masked
        // wrap. The slave reset uses the old master and a low-32-bit product.
        // The native DIV instruction requires a nonzero master increment.
        static std::pair<uint32_t,uint32_t> advance(uint32_t master,uint32_t slave,
                                                   uint32_t masterIncrement,uint32_t slaveIncrement,
                                                   uint32_t fmOffset=0) noexcept
        {
            // FM/Sync kernel0x42150 tests the modulated master wrap, but its
            // reset division retains the unmodulated master increment.
            const uint32_t next=master+masterIncrement+fmOffset;
            if((next&phaseMask)<(master&phaseMask))
                slave=static_cast<uint32_t>((master&phaseMask)*slaveIncrement)/masterIncrement;
            else
                slave+=slaveIncrement;
            return {next,slave};
        }
    };
}
