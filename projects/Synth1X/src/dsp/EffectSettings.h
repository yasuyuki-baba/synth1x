#pragma once

// Value-only effect settings shared by loading and output components.
namespace synth1x
{
    enum class MultiEffectType
    {
        Off = -1,
        AnalogDistortion1 = 0,
        AnalogDistortion2 = 1,
        DigitalDistortion = 2,
        Decimator = 3,
        RingModulator = 4,
        Compressor = 5
    };

    constexpr bool isDistortion(MultiEffectType type) noexcept
    {
        return type==MultiEffectType::AnalogDistortion1
            || type==MultiEffectType::AnalogDistortion2
            || type==MultiEffectType::DigitalDistortion;
    }

    /**
        Delay components (p55-p58, p82, p83, p98)
    */
    struct DelaySettings
    {
        bool  enable   { false }; // p55
        float time     { 0.0f };  // p56
        float feedback { 0.0f };  // p57
        float level    { 0.0f };  // p58
        int   type     { 0 };     // p82
        float spread   { 0.5f };  // p83
        float tone     { 0.5f };  // p98

        bool operator==(const DelaySettings& other) const noexcept
        {
            return enable == other.enable && time == other.time && feedback == other.feedback
                && level == other.level && type == other.type && spread == other.spread && tone == other.tone;
        }
    };

    /**
        Chorus components (p59-p65)
    */
    struct ChorusSettings
    {
        bool  enabled { false };
        int   type { 0 };
        float time { 0.5f };
        float depth { 0.5f };
        float rate { 0.5f };
        float feedback { 0.2f };
        float level { 0.5f };

        bool operator==(const ChorusSettings& other) const noexcept
        {
            return enabled == other.enabled && type == other.type && time == other.time && depth == other.depth
                && rate == other.rate && feedback == other.feedback && level == other.level;
        }
    };

    /**
        EQ components (p66-p70)
    */
    struct EqualizerSettings
    {
        float level { 0.5f };
        float q { 0.5f };
        float tone { 0.5f };
        float freq { 0.5f };
    };

}
