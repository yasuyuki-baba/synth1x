#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace synth1x::dsp
{
    struct OscillatorSync
    {
        static constexpr uint32_t phaseMask=0x07ffffffu;

        // The native reset uses only the low 32 bits of the product, even with FM.
        static uint32_t nativeReset(uint32_t masterPhase,uint32_t masterIncrement,
                                    uint32_t slaveIncrement) noexcept
        {
            return ((masterPhase&phaseMask)*slaveIncrement)/masterIncrement;
        }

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
            void reset() noexcept { mode=Mode::off; pendingStep=0; }
            void resetFm() noexcept { if(mode==Mode::fm)reset(); }

            SlaveFrame prepareFm(int steps,uint32_t masterStart,uint32_t masterEnd,
                                 uint32_t masterIncrement,int32_t fmOffset,float depth,
                                 uint32_t slaveStart,uint32_t slaveIncrement) noexcept
            {
                const int64_t advance=int64_t(masterIncrement)+fmOffset;
                if(!masterIncrement || advance<=0 || advance>phaseMask)
                    return nativeFrame(steps,slaveStart);

                // A late crossing can put the audible reset in the first half of this frame.
                SlaveFrame frame{mode==Mode::fm ? nextPhase : slaveStart,pendingOrigin,
                                 pendingStep ? pendingStep : steps};
                mode=Mode::fm;
                nextPhase=(pendingStep ? pendingOrigin : frame.start)+slaveIncrement;
                pendingStep=0;
                if(masterEnd>=masterStart)return frame;

                // Center the timing error around the host boundary. Fade back to
                // native timing as the FM depth approaches the master increment.
                const double weight=std::clamp(2.0-2.0*std::abs(double(depth))/masterIncrement,0.0,1.0);
                const double shift=weight*(double(masterEnd)/advance-0.5);
                const int step=static_cast<int>(std::ceil((1.0-shift)*steps));
                const auto native=nativeReset(masterStart,masterIncrement,slaveIncrement);
                // A delayed reset has a negative phase origin relative to the next boundary.
                const auto end=static_cast<uint32_t>(static_cast<int64_t>(
                    shift*slaveIncrement+(1.0-weight)*native));
                if(step>steps)
                {
                    pendingStep=step-steps;
                    pendingOrigin=end;
                }
                else
                {
                    if(step<steps)
                    {
                        frame.resetStep=step;
                        frame.resetOrigin=end-slaveIncrement;
                    }
                    nextPhase=end;
                }
                return frame;
            }

            SlaveFrame prepare(bool enabled,int steps,uint32_t masterStart,uint32_t masterEnd,
                               uint32_t masterIncrement,uint32_t slaveStart,uint32_t slaveIncrement) noexcept
            {
                if(!enabled || !masterIncrement)return nativeFrame(steps,slaveStart);
                SlaveFrame frame{mode==Mode::ordinary ? nextPhase : slaveStart,0,steps};
                mode=Mode::ordinary;
                pendingStep=0;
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
            SlaveFrame nativeFrame(int steps,uint32_t slaveStart) noexcept
            {
                reset();
                return {slaveStart,0,steps};
            }

            enum class Mode { off, ordinary, fm };
            Mode mode{Mode::off};
            uint32_t nextPhase{};
            uint32_t pendingOrigin{};
            int pendingStep{};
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
                slave=nativeReset(master,masterIncrement,slaveIncrement);
            else
                slave+=slaveIncrement;
            return {next,slave};
        }
    };
}
