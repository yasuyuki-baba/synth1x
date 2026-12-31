#pragma once
#include "MobileEditorLayout.h"
#include <cmath>
#include <initializer_list>

namespace synth1x::editor
{
enum class MobileSynthPage { all, osc, filter, voice, mod, fx };
inline constexpr std::array<const char*,6> mobileSynthLabels{"All","OSC","Filter/Amp","Voice","Mod","FX"};

inline MobileSynthPage initialMobileSynthPage(int width,int height)
{
    return std::min(width,height)>=600 ? MobileSynthPage::all : MobileSynthPage::osc;
}

inline EditorBounds mobileSynthTabs(const MobileEditorLayout& layout)
{
    return {20,124,layout.width-40,std::clamp(int(std::lround(44/layout.scale)),40,122)};
}

// Only the strip and the background behind the controls receive gestures.
// Use points so a swipe takes the same travel at any host zoom.
inline MobileSynthPage mobileSynthGesture(MobileSynthPage page,EditorBounds tabs,float scale,
                                         float x,float y,float endX,float endY)
{
    const float dx=(endX-x)*scale, dy=(endY-y)*scale;
    constexpr int count=int(mobileSynthLabels.size());
    if(std::abs(dx)>=36 && std::abs(dx)>1.5f*std::abs(dy))
        return MobileSynthPage(std::clamp(int(page)+(dx<0 ? 1 : -1),0,count-1));
    if(std::hypot(dx,dy)<=10 && y>=tabs.y && y<tabs.y+tabs.height &&
       x>=tabs.x && x<tabs.x+tabs.width)
        return MobileSynthPage(std::min(count-1,int((x-tabs.x)*count/tabs.width)));
    return page;
}

struct MobileSynthLayout
{
    using Page=MobileSynthPage;
    std::array<EditorBounds,12> panels{};
    Page page;
    float scale;

    MobileSynthLayout(const MobileEditorLayout& layout,Page selected)
        : page(selected),scale(layout.scale)
    {
        const auto tabs=mobileSynthTabs(layout);
        const int top=tabs.y+tabs.height+8;
        const EditorBounds area{tabs.x,top,tabs.width,layout.footer-top};
        const bool wide=area.width>area.height;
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
                    panels[i]=mapEditorBounds(layout.panels[i],{20,124,area.width,layout.footer-124},area);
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
    }

    int heading(int index) const
    {
        const auto& bounds=panels[index];
        if(page==Page::all)
            return 32*bounds.height/editorPanels()[index].bounds.height;
        return std::min(int(26/scale),bounds.height/(page==Page::osc ? 12 : 6));
    }

    EditorBounds control(int index,int cell) const
    {
        const auto& panel=editorPanels()[index];
        const auto& bounds=panels[index];
        if(page==Page::all)
            return mapEditorBounds(editorControlBounds(panel,cell),panel.bounds,bounds);

        // Each row lists its cell count. Keep related controls (such as
        // envelope stages) together and leave a cell for Delay's tap times.
        const int header=heading(index);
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
            case 0: return bounds.height>bounds.width ? grid({2,4,3,3,2,3,2,3},cell) : grid({6,6,5,5},cell);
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
