#pragma once
#include "CompatibleControlCurve.h"
#include "ControlTables.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace synth1x::dsp
{
    // Isolated non-tempo CLFO clock, Win64 RVA0x14f60/0x14ff0/0x15210.
    // Integration must preserve native setter/advance call boundaries.
    class LfoClock
    {
    public:
        // Read-only dial mappings shared with the editor. One quarter note
        // spans 24 ticks. Only the sync selector rounds the fractional dial.
        static float freeRateHz(float dial) noexcept
        {
            return compatibleControlCurve(dial,[](int value) {
                return lfoRateWords[static_cast<size_t>(value)];
            });
        }

        static int tempoTicks(int rate) noexcept
        {
            constexpr int divisions[] {1536,1152,864,768,576,432,384,288,216,192,
                144,96,84,72,48,42,36,32,24,21,18,16,12,9,8,6,4,3,2,1};
            return divisions[(rate*30)>>7];
        }

        void setRate(float dial) noexcept
        {
            rateDial=std::clamp(dial,0.0f,127.0f);
            rate=static_cast<int>(std::lround(rateDial));
            targetHz=freeRateHz(rateDial);
            slew(1);
            step=targetHz>10.0f ? 32 : 64;
        }

        // Native CLFO RVA0x15255. Kept separate from the integrated free clock:
        // a temporary sync setter also changes history after sync is disabled.
        void setSynchronizedRate(float dial, float bpm) noexcept
        {
            rateDial=std::clamp(dial,0.0f,127.0f);
            // Tempo divisions are discrete choices, separate from free-rate Hz.
            rate=static_cast<int>(std::lround(rateDial));
            const int division=tempoTicks(rate);
            // Tempo knots define discrete periods: the compatible 3 Hz word
            // is just above 3, so its period is 14699, not 14700 frames.
            // Interpolate fractional BPM in Float32 after resolving those words.
            targetHz=compatibleControlCurve(bpm,[division](int tempo) {
                const float pulses=static_cast<float>(tempo)*48.0f;
                const float divided=pulses/static_cast<float>(division);
                return divided*(1.0f/120.0f);
            });
            slew(1);
            step=targetHz > 10.0f ? 32 : 64;
        }

        void setSampleRate(int value) noexcept
        {
            sampleRate = std::max(1,value);
            slew(1);
            step = targetHz > 10.0f ? 32 : 64;
            // The sample-rate setter recalculates even when no slew is pending.
            rescale();
        }

        void resetPhase() noexcept { counter = 0; }

        void advance(int samples) noexcept
        {
            counter += samples;
            if(counter >= period) counter %= period;
            slew(samples);
        }

        int phaseIndex() const noexcept
        {
            return static_cast<int>((static_cast<uint32_t>(counter) << 11) / static_cast<uint32_t>(period));
        }

        int sampleRate = 44100;
        int step = 0;
        float currentHz = 1.0f;
        float targetHz = 1.0f;
        int counter = 0;
        int period = 44100;
        int rate = 0;
        float rateDial = 0;

    private:
        void rescale() noexcept
        {
            // Random ramps interpolate over period - 1 intervals.
            // Bound the quotient before integer conversion at extremely slow sync tempos.
            constexpr float maximum = 1073741824.f;
            const float frames = currentHz > 0 ? static_cast<float>(sampleRate) / currentHz : maximum;
            const int nextPeriod = static_cast<int>(std::clamp(frames, 2.f, maximum));
            const float scaled = static_cast<float>(nextPeriod) * static_cast<float>(counter);
            counter = std::min(nextPeriod - 1, static_cast<int>(scaled / static_cast<float>(period)));
            period = nextPeriod;
        }

        void slew(int samples) noexcept
        {
            if(currentHz == targetHz) return;
            const float denominator = static_cast<float>(sampleRate) * 0.001f;
            const float delta = static_cast<float>(samples) / denominator;
            if(currentHz < targetHz) currentHz = std::min(currentHz + delta,targetHz);
            else currentHz = std::max(currentHz - delta,targetHz);
            rescale();
        }
    };
}
