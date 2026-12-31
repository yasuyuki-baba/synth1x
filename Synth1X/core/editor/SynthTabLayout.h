#pragma once
#include "EditorLayout.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>

namespace synth1x::editor
{
enum class SynthTab { all, osc, filter, voice, mod, fx };
inline constexpr std::array<const char*,6> synthTabLabels{"All","OSC","Filter/Amp","Voice","Mod","FX"};

// Map both edges from the original panel. Shared edges stay together, even
// after many window resizes, and the knobs still draw in uniform units.
inline EditorBounds mapEditorBounds(EditorBounds item,EditorBounds from,EditorBounds to)
{
    const auto x=[&](int edge) {return to.x+((edge-from.x)*to.width+from.width/2)/from.width;};
    const auto y=[&](int edge) {return to.y+((edge-from.y)*to.height+from.height/2)/from.height;};
    return {x(item.x),y(item.y),x(item.x+item.width)-x(item.x),y(item.y+item.height)-y(item.y)};
}

// The host supplies the available area and the original All arrangement.
// Individual tabs use the same grid on every platform.
struct SynthTabArea
{
    EditorBounds bounds;
    float scale;
    std::array<EditorBounds,12> panels;

    EditorBounds tabs() const
    {
        return {bounds.x,bounds.y,bounds.width,std::clamp(int(std::lround(44/scale)),40,122)};
    }
};

inline SynthTabArea desktopSynthTabArea(float scale)
{
    // Keep small windows readable and let zoom above 100% enlarge everything.
    SynthTabArea area{{20,124,1240,666},std::min(1.f,scale),{}};
    for(std::size_t i=0;i<area.panels.size();++i)
        area.panels[i]=editorPanels()[i].bounds;
    return area;
}

// Only the strip and the background behind the controls receive gestures.
// Use points so a swipe takes the same travel at any host zoom.
inline SynthTab synthTabGesture(SynthTab page,EditorBounds tabs,float scale,
                               float x,float y,float endX,float endY)
{
    const float dx=(endX-x)*scale, dy=(endY-y)*scale;
    constexpr int count=int(synthTabLabels.size());
    if(std::abs(dx)>=36 && std::abs(dx)>1.5f*std::abs(dy))
        return SynthTab(std::clamp(int(page)+(dx<0 ? 1 : -1),0,count-1));
    if(std::hypot(dx,dy)<=10 && y>=tabs.y && y<tabs.y+tabs.height &&
       x>=tabs.x && x<tabs.x+tabs.width)
        return SynthTab(std::min(count-1,int((x-tabs.x)*count/tabs.width)));
    return page;
}

struct SynthTabLayout
{
    using Page=SynthTab;
    std::array<EditorBounds,12> panels{};
    Page page;
    float scale;
    int previewHeight=0;
    bool delayAndEqOnly=false;

    SynthTabLayout(const SynthTabArea& layout,Page selected,bool enabled=true)
        : page(enabled ? selected : Page::all),scale(layout.scale)
    {
        if(!enabled)
        {
            panels=layout.panels;
            return;
        }
        const auto tabs=layout.tabs();
        const int top=tabs.y+tabs.height+8;
        const EditorBounds area{tabs.x,top,tabs.width,layout.bounds.y+layout.bounds.height-top};
        // Keep two FX columns on portrait tablets with room for four dials per panel.
        const bool wide=area.width>area.height || (page==Page::fx && area.width*scale>=720);
        const auto tile=[&](int x,int y,int width,int height,int columns,int rows) {
            const int w=area.width+10, h=area.height+8;
            return EditorBounds{area.x+x*w/columns,area.y+y*h/rows,
                (x+width)*w/columns-x*w/columns-10,(y+height)*h/rows-y*h/rows-8};
        };
        // Use the panel order in editorPanels(). Empty bounds hide a section.
        switch(page)
        {
            case Page::all:
                for(std::size_t i=0;i<panels.size();++i)
                    panels[i]=mapEditorBounds(layout.panels[i],layout.bounds,area);
                break;
            case Page::osc:
                panels[0]=area;
                break;
            case Page::filter:
                panels[1]=wide ? tile(0,0,1,1,2,1) : tile(0,0,1,3,1,5);
                panels[2]=wide ? tile(1,0,1,1,2,1) : tile(0,3,1,2,1,5);
                break;
            case Page::voice:
                for(int i=0;i<3;++i)
                    panels[5+i]=wide ? tile(i,0,1,1,3,1) : tile(0,i,1,1,1,3);
                break;
            case Page::mod:
                for(int i=0;i<2;++i)
                    panels[3+i]=wide ? tile(i,0,1,1,2,1) : tile(0,i,1,1,1,2);
                break;
            case Page::fx:
                for(int i=0;i<4;++i)
                    panels[8+i]=wide ? tile(i%2,i/2,1,1,2,2) : tile(0,i,1,1,1,4);
                break;
        }
        // Reserve room for every control row first. Show the whole set of
        // previews together so neighbouring sections keep aligned controls.
        if(page==Page::all || area.width*scale<540 || area.height*scale<400) return;
        // Plot lettering and insets stop shrinking at one logical unit per point.
        const float plotScale=page==Page::osc ? std::min(1.f,scale) : scale;
        int height=int(166/plotScale);
        // Portrait tablets have space for a second row of sources. Limit
        // its height on narrow displays to keep the side-by-side plots legible.
        if(page==Page::osc && oscillatorRows()==6)
            height=std::min(int(270/plotScale),int(area.width*.36f));
        const int gap=int(14/scale);
        int spare=height+gap;
        for(int i=0;i<int(panels.size());++i)
        {
            const auto& panel=panels[i];
            if(!panel.width) continue;
            if(panel.width*scale<280) return;
            const int rows=i==0 ? oscillatorRows() : i==1 ? 3 : 2;
            const int free=panel.height-heading(i)-6-int(rows*88/scale);
            spare=std::min(spare,free);
            height=std::min(height,int(panel.height*.30f));
        }
        // At intermediate heights keep the existing Delay and EQ plots
        // by sharing the spare space across both rows.
        const int minimum=page==Page::fx ? 64 : 96;
        delayAndEqOnly=page==Page::fx && (spare-gap)*scale<minimum;
        height=std::min(height,(delayAndEqOnly ? 2 : 1)*spare-gap);
        if(height*plotScale<minimum) return;
        previewHeight=height;
        if(delayAndEqOnly)
        {
            const int shift=(height+gap)/2;
            panels[8].height-=shift;
            panels[9].height-=shift;
            if(!wide) panels[9].y-=shift;
            panels[10].y-=wide ? shift : 2*shift;
            panels[11].y-=shift;
            panels[10].height+=shift;
            panels[11].height+=shift;
        }
    }

    int heading(int index) const
    {
        const auto& bounds=panels[index];
        if(page==Page::all)
            return 32*bounds.height/editorPanels()[index].bounds.height;
        return std::min(int(26/scale),bounds.height/(page==Page::osc ? 12 : 6));
    }

    EditorBounds preview(int index) const
    {
        const auto& panel=panels[index];
        if(!previewHeight || !panel.width || (delayAndEqOnly && index<10)) return {};
        const int inset=int(12/scale);
        return {panel.x+inset,panel.y+heading(index)+int(6/scale),
                panel.width-2*inset,previewHeight};
    }

    int oscillatorRows() const
    {
        const auto& panel=panels[0];
        if(panel.height<=panel.width) return 4;
        // Keep the modulation and shared dials in two rows where five
        // controls fit across. Phones split each of those rows in two.
        return panel.width*scale>=540 ? 6 : 8;
    }

    EditorBounds control(int index,int cell) const
    {
        const auto& panel=editorPanels()[index];
        const auto& bounds=panels[index];
        if(page==Page::all)
            return mapEditorBounds(editorControlBounds(panel,cell),panel.bounds,bounds);

        // Each row lists its cell count. Keep related controls (such as
        // envelope stages) together and leave a cell for Delay's tap times.
        const auto graph=preview(index);
        const int header=graph.height ? graph.y+graph.height+int(8/scale)-bounds.y : heading(index);
        const auto grid=[&](std::initializer_list<int> rows,int slot) {
            int row=0;
            for(int columns:rows)
            {
                if(slot<columns)
                {
                    const int w=bounds.width-16,h=bounds.height-header-6;
                    const int n=int(rows.size());
                    return EditorBounds{bounds.x+8+slot*w/columns,bounds.y+header+row*h/n,
                        (slot+1)*w/columns-slot*w/columns,(row+1)*h/n-row*h/n};
                }
                slot-=columns;
                ++row;
            }
            return EditorBounds{};
        };
        switch(index)
        {
            case 0:
                if(oscillatorRows()==4) return grid({6,6,5,5},cell);
                if(oscillatorRows()==6) return grid({2,4,3,3,5,5},cell);
                return grid({2,4,3,3,2,3,2,3},cell);
            case 1: return grid({4,4,3},cell);
            case 2: return grid({4,2},cell);
            case 3: case 4: return grid({3,4},cell);
            case 5: case 11: return grid({2,2},cell);
            case 6: return grid({3,3},cell);
            case 7: return grid({2,3},cell);
            case 8: return grid({2,3},cell==2 ? 4 : cell>2 ? cell-1 : cell);
            case 9: return grid({4,3},cell);
            case 10: return grid({4,4},cell==6 ? 7 : cell);
            default: return {};
        }
    }

    EditorBounds delayTiming() const
    {
        constexpr int delay=10;
        if(!panels[delay].width) return {};
        if(page==Page::all)
            return mapEditorBounds(editorDelayTimingBounds,editorPanels()[delay].bounds,panels[delay]);
        const auto time=control(delay,2);
        const auto below=control(delay,4);
        return {time.x,below.y,time.width,below.height};
    }
};
}
