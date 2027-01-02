#pragma once
#include "WaveTableBank.h"
#include <algorithm>
#include <cstdint>

namespace synth1x::dsp
{
    struct SubOscillator
    {
        struct TableCache
        {
            const WaveTableBank* bank {};
            uint64_t revision {};
            float frequency {};
            int shape {};
            bool native {};
            const float* table {};
            WaveTableBank::FrequencyBand band {};

            const float* select(const WaveTableBank& source,int newShape,float hz,bool useNative)
            {
                if(bank!=&source || revision!=source.tableRevision() || shape!=newShape
                    || native!=useNative || (frequency!=hz && !(useNative && band.contains(hz))))
                {
                    table=useNative ? source.getNativeTableFor(newShape,hz,&band).first
                                    : source.getTableFor(newShape,hz).first;
                    bank=&source;revision=source.tableRevision();shape=newShape;
                    frequency=hz;native=useNative;
                }
                return table;
            }
        };

        // Win64 0x2943b, followed by 0x3e540. Preserve the serialized knob.
        static float level(int dial) noexcept
        {
            return static_cast<float>(std::clamp(dial,0,127)*4)/127.0f;
        }
        static float denominator(float level,float mix) noexcept
        {
            return (level+1.0f)*(1.0f-mix)+mix;
        }
        static float normalizer(float level,float mix) noexcept
        {
            return 1.0f/denominator(level,mix);
        }
        // Kernels share OSC1's full accumulator. Bit 27 is significant below.
        static uint32_t readPhase(uint32_t phase,bool down) noexcept
        {
            return down ? phase >> 1 : phase;
        }
    };
}
