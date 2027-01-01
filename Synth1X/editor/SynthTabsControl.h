#pragma once
#include "EditorControls.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "PreviewDrag.h"
#include "editor/SynthTabLayout.h"

namespace synth1x::editor::native
{
// Attached behind the panel controls. A drag that starts on a dial, selector
// or key stays captured by that control, even when it crosses the strip.
class SynthTabsControl final : public IControl
{
public:
    explicit SynthTabsControl(bool tabbed) : IControl(IRECT()),enabled(tabbed)
    {
        mDblAsSingleClick=true;
        mIgnoreMouse=!enabled;
    }

    void resize(const SynthTabArea& next,SynthTab initial=SynthTab::all)
    {
        cancelGesture();
        layout=next;
        if(!selectionMade) selected=initial;
        // Swipes and graph drags use the whole panel, but edits below the
        // strip need not repaint or remeasure its six labels.
        SetRECT(rect(layout.tabs()));
        SetTargetRECT(rect(layout.bounds));
        arrange();
    }

    void showSynth(bool visible)
    {
        if(!visible) cancelGesture();
        Hide(!visible);
        arrange();
    }

    bool tabbed() const { return enabled; }
    bool focused() const { return enabled && selected!=SynthTab::all; }
    float layoutScale() const { return layout.scale; }

    void setTabbed(bool value)
    {
        if(value==enabled) return;
        cancelGesture();
        enabled=value;
        mIgnoreMouse=!enabled;
        arrange();
        GetUI()->SetAllControlsDirty();
    }

    void Draw(IGraphics& g) override
    {
        if(!enabled || !layout.bounds.width) return;
        const auto colors=controlAppearance(*this);
        const auto bar=rect(layout.tabs());
        const float width=bar.W()/synthTabLabels.size();
        for(int i=0;i<int(synthTabLabels.size());++i)
        {
            const bool active=i==int(selected);
            const auto box=IRECT(bar.L+i*width+1,bar.T,bar.L+(i+1)*width-1,bar.B);
            g.FillRoundRect(active ? colors.accent : colors.panel,box,5.f);
            const auto* label=synthTabLabels[i];
            const IText text(std::min(16.f/layout.scale,bar.H()*.46f),
                             active ? colors.background : colors.text,"Synth1XUIBold");
            IRECT measured;
            g.MeasureText(text,label,measured);
            const float fit=(box.W()-8)/std::max(1.f,measured.W());
            g.DrawText(text.WithSize(text.mSize*std::min(1.f,fit)),label,box);
        }
    }

    void OnMouseDown(float x,float y,const IMouseMod& mod) override
    {
        cancelGesture();
        if(mod.R) return;
        startX=x;
        startY=y;
        if(focused())
            if(const auto handle=previewHandleAt(*GetUI(),x,y))
            {
                drag.begin(*GetUI(),handle,mod.IsTouch());
                return;
            }
        navigating=true;
    }

    void OnMouseDrag(float x,float y,float,float,const IMouseMod&) override
    {
        drag.move(x-startX,startY-y);
    }

    void cancelGesture()
    {
        drag.finish();
        navigating=false;
    }

    void OnTouchCancelled(float,float,const IMouseMod&) override { cancelGesture(); }

    void releaseUncapturedDrag()
    {
        // Resizing and opening a popup can drop capture without a mouse-up.
        if(drag.active() && !GetUI()->ControlIsCaptured(this)) cancelGesture();
    }

    void OnMouseOver(float x,float y,const IMouseMod&) override
    {
        if(!focused()) return;
        const auto handle=previewHandleAt(*GetUI(),x,y);
        GetUI()->SetMouseCursor(!handle ? ECursor::ARROW : handle.vertical.parameter<0 ? ECursor::SIZEWE :
                                handle.horizontal.parameter<0 ? ECursor::SIZENS : ECursor::SIZEALL);
    }

    void OnMouseOut() override { GetUI()->SetMouseCursor(); }

    void OnMouseUp(float x,float y,const IMouseMod&) override
    {
        const bool navigate=navigating;
        cancelGesture();
        if(!navigate || !enabled || IsHidden() || !layout.bounds.width) return;
        const auto next=synthTabGesture(selected,layout.tabs(),GetUI()->GetDrawScale(),startX,startY,x,y);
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
        if(!layout.bounds.width) return;
        auto& g=*GetUI();
        const SynthTabLayout synth(layout,selected,enabled);
        for(int i=0;i<int(editorPanels().size());++i)
        {
            auto* section=g.GetControlWithTag(panelTag+i)->As<SectionControl>();
            const bool visible=!IsHidden() && synth.panels[i].width>0;
            section->Hide(!visible);
            if(visible)
            {
                section->setHeading(synth.heading(i),focused(),layout.scale);
                section->SetTargetAndDrawRECTs(rect(synth.panels[i]));
            }
            if(auto* preview=g.GetControlWithTag(previewTag+i))
            {
                const auto bounds=synth.preview(i);
                preview->Hide(!visible || !bounds.height);
                if(!preview->IsHidden()) preview->SetTargetAndDrawRECTs(rect(bounds));
            }
            const auto& controls=editorPanels()[i].controls;
            for(int cell=0;cell<int(controls.size());++cell)
            {
                auto* control=g.GetControlWithTag(parameterTag+controls[cell].parameter);
                control->Hide(!visible);
                if(!visible) continue;
                auto bounds=rect(synth.control(i,cell));
                if(focused())
                {
                    // Leave empty space in large cells available for swiping.
                    const bool dial=dynamic_cast<PanelKnobControl*>(control)!=nullptr;
                    bounds=bounds.GetCentredInside(std::min(bounds.W(),(dial ? 144.f : 220.f)/layout.scale),
                                                   std::min(bounds.H(),(dial ? 144.f : 68.f)/layout.scale));
                }
                control->SetTargetAndDrawRECTs(bounds);
            }
        }
        const auto timing=synth.delayTiming();
        for(int line=0;line<3;++line)
        {
            auto* control=g.GetControlWithTag(delayTimingTag+line);
            control->Hide(IsHidden() || timing.width==0);
            if(control->IsHidden()) continue;
            const float size=enabled ? std::min({timing.height*.28f,timing.width*.115f,14.f/layout.scale})
                                     : Typography::auxiliary;
            const float spacing=enabled ? size*1.18f : timing.height/3.f;
            const float y=timing.y+timing.height*.5f+(line-1)*spacing;
            control->SetText(control->GetText().WithSize(size));
            control->SetTargetAndDrawRECTs(IRECT(timing.x,y-spacing*.5f,timing.x+timing.width,y+spacing*.5f));
        }
    }

    SynthTabArea layout{};
    bool enabled;
    SynthTab selected=SynthTab::all;
    bool selectionMade=false;
    PreviewDrag drag;
    bool navigating=false;
    float startX=0, startY=0;
};
}
