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

struct MobileLibraryHeader
{
    EditorBounds summary, comparison, copyA, copyB, add, save, tabs;
};

inline MobileLibraryHeader mobileLibraryHeader(int width)
{
    const int tabs=std::min(360,width-520);
    const int left=width-tabs-380;
    return {{20,82,left-28,30},{left,82,72,30},{left+80,82,52,30},{left+140,82,52,30},
            {left+200,82,80,30},{left+288,82,64,30},{width-tabs-20,82,tabs,30}};
}

struct MobileEditorLayout
{
    int width,height,footer;
    float scale;
    std::array<EditorBounds,12> panels;
};

// The host supplies points. Choose the arrangement which gives the controls
// the largest uniform scale. Distribute spare room between the controls.
inline MobileEditorLayout mobileEditorLayout(int width,int height,bool keyboard)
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
    if(fit(1000,1140)>fit(w,end)) {w=1000;end=1140;arrangement=&tablet;}
    if(fit(720,1464)>fit(w,end)) {w=720;end=1464;arrangement=&phone;}
    const float scale=std::clamp(fit(w,end),editorHostMinimumScale,editorMaximumScale);
    // All tabs share the same canvas, within the SDK's logical size limits.
    const int canvasWidth=std::clamp(int(width/scale),w,3840);
    const int canvasHeight=std::clamp(int(height/scale),end+bottom,2520);
    MobileEditorLayout layout{canvasWidth,canvasHeight,canvasHeight-bottom,scale,{}};
    for(std::size_t i=0;i<layout.panels.size();++i)
    {
        const auto source=arrangement ? (*arrangement)[i] : editorPanels()[i].bounds;
        layout.panels[i]=mapEditorBounds(source,{20,124,w-40,end-124},
                                        {20,124,canvasWidth-40,layout.footer-124});
    }
    return layout;
}

struct MobileMidiLayout
{
    // Bend range, then input, sensitivity and destination for each assignment.
    std::array<EditorBounds,7> controls;
    EditorBounds programs;
    std::array<EditorBounds,2> dividers;
};

inline MobileMidiLayout mobileMidiLayout(EditorBounds panel)
{
    MobileMidiLayout midi{};
    const int left=panel.x+panel.width/20, width=panel.width-2*(left-panel.x);
    const int top=panel.y+32;
    const int general=std::min(210,(panel.height-32)/4);
    const int row=(panel.height-32-general)/2;
    const int half=std::min(340,width/2-16);
    const int center=left+width/2;
    midi.controls[0]={center-16-half,top+(general-112)/2,half,112};
    midi.programs={center+16,top+(general-72)/2,half,72};
    for(int i=0;i<2;++i)
    {
        const int y=top+general+i*row;
        midi.dividers[i]={left,y,width,1};
        const int cell=1+3*i;
        const int knob=std::min(204,row-40);
        if(panel.width<1100)
        {
            // Stack the two selectors next to the sensitivity dial.
            const int split=width*3/5;
            midi.controls[cell]={left,y+row/4-56,split,112};
            midi.controls[cell+1]={left+split+12,y+(row-knob)/2,width-split-12,knob};
            midi.controls[cell+2]={left,y+3*row/4-56,split,112};
        }
        else
        {
            const int field=std::min(480,(width-260)/2);
            midi.controls[cell]={center-130-field,y+row/2-56,field,112};
            midi.controls[cell+1]={center-116,y+(row-knob)/2,232,knob};
            midi.controls[cell+2]={center+130,y+row/2-56,field,112};
        }
    }
    return midi;
}

struct MobileLibraryLayout
{
    EditorBounds search,bank,previous,next,tags,favorites,refresh,clear;
    EditorBounds matches,activity,filters,list;
    EditorBounds manualLabel,manualTags,autoTags;
    std::size_t rows;
};

inline MobileLibraryLayout mobileLibraryLayout(const MobileEditorLayout& layout)
{
    MobileLibraryLayout library{};
    const int right=layout.width-20, width=right-20;
    const bool wrap=width<1200;
    const int height=wrap ? 56 : 46;
    const int top=132;
    // Search and bank navigation share the first row on a narrow screen.
    const int end=wrap ? right : 20+width*53/100;
    const int split=(end-108-20)/2;
    library.search={20,top,split-6,height};
    library.bank={20+split+6,top,split-6,height};
    library.previous={end-100,top,46,height};
    library.next={end-50,top,50,height};
    const int left=wrap ? 20 : end+12, y=wrap ? top+height+8 : top;
    const int unit=(right-left)/4;
    library.tags={left,y,unit*5/4-8,height};
    library.favorites={left+unit*5/4,y,unit-8,height};
    library.refresh={left+unit*9/4,y,unit*3/4-8,height};
    library.clear={left+3*unit,y,right-left-3*unit,height};
    const int status=y+height+8;
    library.matches={20,status,214,28};
    library.activity={20,status+28,214,2};
    library.filters={244,status,right-244,30};
    const int listTop=status+60;
    const int bottom=layout.footer-48;
    library.list={20,listTop,width,bottom-10-listTop};
    library.manualLabel={20,bottom,96,40};
    library.manualTags={122,bottom,right-260,40};
    library.autoTags={right-128,bottom,128,40};
    // Fit whole rows. Keep the touch targets useful at phone scale.
    const int rowHeight=std::max(40,int(32/layout.scale));
    library.rows=std::max(1,library.list.height/rowHeight);
    return library;
}
}
