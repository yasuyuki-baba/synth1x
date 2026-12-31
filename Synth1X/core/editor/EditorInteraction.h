#pragma once
#include "EditorLayout.h"
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace synth1x::editor
{
// Shared by the native selector and portable interaction tests. Values are
// original source words; popup indices never become host parameter ranges.
inline std::optional<int> editorSelectedSourceValue(const std::vector<EditorChoice>& choices,int selection)
{
    if(selection<0 || selection>=static_cast<int>(choices.size())) return std::nullopt;
    return choices[static_cast<size_t>(selection)].value;
}
inline int editorToggledSourceValue(double source) noexcept { return source!=0 ? 0 : 1; }
inline std::optional<int> editorKnobDoubleClickSource(int parameter) noexcept
{
    if (parameter==50 || parameter==51) return 64; // Neutral MIDI sensitivity.
    return std::nullopt;
}
inline std::string editorChoiceDisplay(bool toggle,double source,const std::vector<EditorChoice>& choices)
{
    if(toggle) return source!=0 ? "ON" : "OFF";
    for(const auto& choice:choices) if(std::abs(source-choice.value)<.001) return choice.label;
    return source==0 ? "Default" : "Custom";
}

inline int editorEffectType(double source)
{
    const auto type=std::round(source);
    return type>=0 && type<=9 && std::abs(source-type)<.001 ? static_cast<int>(type) : -1;
}

// In parameter order (79-81). Host and MIDI names stay fixed across types.
inline std::array<const char*,3> editorEffectKnobLabels(double source)
{
    switch (editorEffectType(source)) {
        case -1: return {"Control 1","Control 2","Output"};
        case 0: case 1: case 2: return {"Drive","Tone","Output"};
        case 3: return {"Hold","Bit Depth","Mix"};
        case 4: return {"Frequency",nullptr,"Mix"}; // Ring Modulator reserves the second control.
        case 5: return {"Comp","Attack","Output"};
        default: return {"Depth","Rate","Feedback"};
    }
}
}
