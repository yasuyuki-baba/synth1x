#pragma once
#include "EditorLayout.h"
#include "EditorResize.h"
#include <array>

namespace synth1x::editor
{
// Map both edges from the original panel. Shared edges stay together, even
// after many window resizes, and the knobs still draw in uniform units.
inline EditorBounds mapEditorBounds(EditorBounds item,EditorBounds from,EditorBounds to)
{
    const auto x=[&](int edge) {return to.x+((edge-from.x)*to.width+from.width/2)/from.width;};
    const auto y=[&](int edge) {return to.y+((edge-from.y)*to.height+from.height/2)/from.height;};
    return {x(item.x),y(item.y),x(item.x+item.width)-x(item.x),y(item.y+item.height)-y(item.y)};
}

struct MobileEditorLayout
{
    int width,height,footer;
    float scale;
    std::array<EditorBounds,12> panels;
};

// The host supplies points. Choose the arrangement which gives the controls
// the largest uniform scale. Distribute spare room between the controls.
inline MobileEditorLayout mobileEditorLayout(int width,int height,bool keyboard,bool synth)
{
    using Panels=decltype(MobileEditorLayout::panels);
    // Same section order as editorPanels(). Keep the original cells within
    // each section, including oscillator groups and the delay readout.
    static constexpr Panels tablet {{
        {20,124,548,320}, {580,124,400,272}, {580,404,400,200}, // Oscillators, Filter, Amplifier
        {20,612,312,156}, {344,612,312,156},                  // LFOs
        {20,452,208,152}, {236,452,332,152}, {668,612,312,156}, // Voice, Unison, Arpeggiator
        {20,776,474,178}, {506,776,474,178}, {20,962,588,178}, {620,962,360,178}
    }};
    static constexpr Panels phone {{
        {20,124,680,320}, {20,612,356,272}, {20,892,356,200},
        {388,612,312,156}, {388,776,312,156},
        {20,452,244,152}, {272,452,428,152}, {388,940,312,152},
        {20,1100,328,178}, {360,1100,340,178}, {20,1286,428,178}, {460,1286,240,178}
    }};
    const int bottom=50+(keyboard ? 96 : 0);
    const auto fit=[&](int w,int end) {
        return std::min(float(width)/w,float(height)/(end+bottom));
    };
    int w=1280,end=790;
    const Panels* arrangement=nullptr;
    if(synth && fit(1000,1140)>fit(w,end)) {w=1000;end=1140;arrangement=&tablet;}
    if(synth && fit(720,1464)>fit(w,end)) {w=720;end=1464;arrangement=&phone;}
    const float scale=std::clamp(fit(w,end),editorHostMinimumScale,editorMaximumScale);
    // Library and MIDI keep their fixed table columns. For extreme host
    // proportions keep the canvas within the SDK's logical size limits.
    const int canvasWidth=synth ? std::clamp(int(width/scale),w,3840) : w;
    const int canvasHeight=synth ? std::clamp(int(height/scale),end+bottom,2520) : end+bottom;
    MobileEditorLayout layout{canvasWidth,canvasHeight,canvasHeight-bottom,scale,{}};
    for(std::size_t i=0;i<layout.panels.size();++i)
    {
        const auto source=arrangement ? (*arrangement)[i] : editorPanels()[i].bounds;
        layout.panels[i]=mapEditorBounds(source,{20,124,w-40,end-124},
                                        {20,124,canvasWidth-40,layout.footer-124});
    }
    return layout;
}
}
