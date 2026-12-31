#pragma once
#include "EditorControls.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "editor/MobileSynthLayout.h"

namespace synth1x::editor::native
{
// Attached behind the panel controls. A drag that starts on a dial, selector
// or key stays captured by that control, even when it crosses the strip.
class MobileSynthControl final : public IControl
{
public:
    MobileSynthControl() : IControl(IRECT()) { mDblAsSingleClick=true; }

    void resize(const MobileEditorLayout& next,int width,int height)
    {
        layout=next;
        if(!selectionMade) selected=initialMobileSynthPage(width,height);
        const auto tabs=mobileSynthTabs(layout);
        SetTargetAndDrawRECTs(IRECT(tabs.x,tabs.y,tabs.x+tabs.width,layout.footer));
        arrange();
    }

    void showSynth(bool visible)
    {
        Hide(!visible);
        arrange();
    }

    bool focused() const { return selected!=MobileSynthPage::all; }

    void Draw(IGraphics& g) override
    {
        if(!layout.width) return;
        const auto colors=controlAppearance(*this);
        const auto bar=rect(mobileSynthTabs(layout));
        const float width=bar.W()/mobileSynthLabels.size();
        for(int i=0;i<int(mobileSynthLabels.size());++i)
        {
            const bool active=i==int(selected);
            const auto box=IRECT(bar.L+i*width+1,bar.T,bar.L+(i+1)*width-1,bar.B);
            g.FillRoundRect(active ? colors.accent : colors.panel,box,5.f);
            const auto* label=mobileSynthLabels[i];
            const IText text(std::min(16.f/layout.scale,bar.H()*.46f),
                             active ? colors.background : colors.text,"Synth1XUIBold");
            IRECT measured;
            g.MeasureText(text,label,measured);
            const float fit=(box.W()-8)/std::max(1.f,measured.W());
            g.DrawText(text.WithSize(text.mSize*std::min(1.f,fit)),label,box);
        }
    }

    void OnMouseDown(float x,float y,const IMouseMod&) override
    {
        startX=x;
        startY=y;
    }

    void OnMouseUp(float x,float y,const IMouseMod&) override
    {
        if(IsHidden() || !layout.width) return;
        const auto next=mobileSynthGesture(selected,mobileSynthTabs(layout),layout.scale,startX,startY,x,y);
        if(next==selected) return;
        // Never hide a parameter during an active host automation gesture.
        auto& g=*GetUI();
        for(const auto& panel:editorPanels())
            for(const auto& item:panel.controls)
                if(g.ControlIsCaptured(g.GetControlWithTag(parameterTag+item.parameter))) return;
        selected=next;
        selectionMade=true;
        arrange();
        g.SetAllControlsDirty();
    }

private:
    // Reuse the controls and their parameter bindings. In particular, avoid
    // IGraphics::Resize here, which would release touches on held piano keys.
    void arrange()
    {
        if(!layout.width) return;
        auto& g=*GetUI();
        const MobileSynthLayout synth(layout,selected);
        for(int i=0;i<int(editorPanels().size());++i)
        {
            auto* section=g.GetControlWithTag(panelTag+i)->As<SectionControl>();
            const bool visible=!IsHidden() && synth.panels[i].width>0;
            section->Hide(!visible);
            if(visible)
            {
                section->setMobileHeading(synth.heading(i),focused());
                section->SetTargetAndDrawRECTs(rect(synth.panels[i]));
            }
            const auto& controls=editorPanels()[i].controls;
            for(int cell=0;cell<int(controls.size());++cell)
            {
                auto* control=g.GetControlWithTag(parameterTag+controls[cell].parameter);
                control->Hide(!visible);
                if(visible) control->SetTargetAndDrawRECTs(rect(synth.control(i,cell)));
            }
        }
        const auto timing=synth.delayTiming();
        for(int line=0;line<3;++line)
        {
            auto* control=g.GetControlWithTag(delayTimingTag+line);
            control->Hide(IsHidden() || timing.width==0);
            if(control->IsHidden()) continue;
            const float size=std::min({timing.height*.28f,timing.width*.115f,14.f/layout.scale});
            const float y=timing.y+timing.height*.5f+(line-1)*size*1.18f;
            control->SetText(control->GetText().WithSize(size));
            control->SetTargetAndDrawRECTs(IRECT(timing.x,y-size*.58f,timing.x+timing.width,y+size*.58f));
        }
    }

    MobileEditorLayout layout{};
    MobileSynthPage selected=MobileSynthPage::all;
    bool selectionMade=false;
    float startX=0, startY=0;
};
}
