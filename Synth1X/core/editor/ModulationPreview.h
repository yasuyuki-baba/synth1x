#pragma once
#include <array>

namespace synth1x::editor
{
// Source dials only. No running voice, LFO clock or held random target.
struct ModulationInput
{
    struct Route
    {
        bool enabled{};
        int destination{};
        float amount{};
        bool operator==(const Route&) const = default;
    };

    float cutoff{},filterDepth{63},pitch{},fm{},width{};
    bool noise{},ring{},pulse{};
    Route oscillatorEnvelope;
    std::array<Route,2> lfos{};
    bool operator==(const ModulationInput&) const = default;
};

// Signed fractions of knob travel, relative to the unchanged pointer.
struct ModulationRange
{
    float envelope{},lfoLow{},lfoHigh{};
    bool hasEnvelope() const { return envelope!=0; }
    bool hasLfo() const { return lfoLow!=lfoHigh; }
    bool operator==(const ModulationRange&) const = default;
};

struct ModulationPreview
{
    ModulationRange cutoff,pitch,fm,width;

    explicit ModulationPreview(const ModulationInput& input);
};
}
