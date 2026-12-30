#pragma once
#include "IGraphics.h"
#include "IVKeyboardControl.h"

namespace synth1x::editor::native
{
class ScreenKeyboardControl final : public iplug::igraphics::IVKeyboardControl
{
public:
    using IVKeyboardControl::IVKeyboardControl;

    void OnMouseOut() override
    {
        // iPad pointer hover can end independently of a captured touch. The
        // SDK's hover exit forgets the key needed by drag, up and cancel.
        if (GetUI()->ControlIsCaptured(this)) return;
        releaseKey();
        IVKeyboardControl::OnMouseOut();
    }

    void OnMouseDrag(float x, float y, float dx, float dy, const iplug::igraphics::IMouseMod& mod) override
    {
        // A focus change may have released the key before the drag ended.
        if (mLastTouchedKey >= 0)
            IVKeyboardControl::OnMouseDrag(x, y, dx, dy, mod);
    }

    void OnResize() override
    {
        // IGraphics drops capture on resize without sending a cancellation.
        // A layout pass alone can also call OnResize while still playing.
        if (mLastTouchedKey >= 0 && !GetUI()->ControlIsCaptured(this))
            releaseKey();
        IVKeyboardControl::OnResize();
    }

    void releaseKey() { OnMouseUp(0, 0, {}); }
};
}
