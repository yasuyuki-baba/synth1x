#pragma once
#include "EditorControlTags.h"
#include "editor/PreviewHandle.h"
#include "IGraphics.h"
#include "IControl.h"

namespace synth1x::editor::native
{
PreviewHandle previewHandleAt(iplug::igraphics::IGraphics& g,float x,float y);

// The unbound tab surface captures graph drags. Capturing the preview itself
// would open host gestures for every parameter it observes.
class PreviewDrag
{
    using IControl=iplug::igraphics::IControl;
    struct Axis
    {
        IControl* knob{};
        double start{};
        PreviewHandle::Axis mapping;
        bool editing{};

        void move(float delta,float threshold)
        {
            if(!knob || knob->IsDisabled()) return;
            if(!editing && std::abs(delta)<threshold) return;
            const int id=knob->GetParamIdx();
            const double next=mapping.value(start,delta);
            if(next==knob->GetValue()) return;
            if(!editing)
            {
                editing=true;
                knob->GetDelegate()->BeginInformHostOfParamChangeFromUI(id);
            }
            knob->SetValueFromUserInput(next);
        }

        void finish()
        {
            if(!knob) return;
            knob->SetIgnoreMouse(false);
            if(editing) knob->GetDelegate()->EndInformHostOfParamChangeFromUI(knob->GetParamIdx());
            *this={};
        }
    };
public:
    void begin(iplug::igraphics::IGraphics& g,PreviewHandle handle,bool touch)
    {
        threshold=(touch ? 3.f : 1.f)/g.GetDrawScale();
        const auto axis=[&](PreviewHandle::Axis mapping) -> Axis {
            const int id=mapping.parameter;
            if(id<0) return {};
            auto* knob=g.GetControlWithTag(parameterTag+id);
            if(!knob || knob->IsHidden() || knob->IsDisabled() || knob->GetIgnoreMouse() || g.ControlIsCaptured(knob)) return {};
            // Another finger can still play the keyboard or edit other knobs.
            knob->SetIgnoreMouse(true);
            return {knob,knob->GetValue(),mapping};
        };
        horizontal=axis(handle.horizontal);
        vertical=axis(handle.vertical);
    }

    void move(float dx,float dy)
    {
        horizontal.move(dx,threshold);
        vertical.move(dy,threshold);
    }

    bool active() const { return horizontal.knob || vertical.knob; }

    void finish()
    {
        horizontal.finish();
        vertical.finish();
    }
private:
    Axis horizontal,vertical;
    float threshold{};
};
}
