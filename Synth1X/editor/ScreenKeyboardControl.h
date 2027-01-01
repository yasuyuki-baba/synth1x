#pragma once
#include "IGraphics.h"
#include "IVKeyboardControl.h"
#ifdef OS_IOS
#include <algorithm>
#include "core/editor/KeyboardTouches.h"
#include <vector>
#endif

namespace synth1x::editor::native
{
class ScreenKeyboardControl final : public iplug::igraphics::IVKeyboardControl
{
#ifdef OS_IOS
    auto keySender()
    {
        return [this](int key, int velocity) { sendKey(key, velocity); };
    }
#endif
public:
    using IVKeyboardControl::IVKeyboardControl;

    // The hidden keyboard still receives MIDI, but lies outside the canvas.
    // Showing it invalidates the editor, including any held keys.
    bool IsDirty() override { return !IsHidden() && IVKeyboardControl::IsDirty(); }

#ifdef OS_IOS
    void OnInit() override
    {
        IVKeyboardControl::OnInit();
        SetWantsMultiTouch();
    }

    void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        releaseUncapturedTouches();
        touches.begin(mod.touchID, keySender());
        moveTouch(x, y, mod.touchID);
    }

    void OnMouseUp(float, float, const iplug::igraphics::IMouseMod& mod) override
    {
        touches.end(mod.touchID, keySender());
    }

    void OnTouchCancelled(float, float, const iplug::igraphics::IMouseMod& mod) override
    {
        touches.end(mod.touchID, keySender());
    }

    void releaseUncapturedTouches()
    {
        // A popup can clear IGraphics capture without sending a cancellation.
        if (touches.empty())
            return;
        capturedTouches.clear();
        GetUI()->GetTouches(this, capturedTouches);
        touches.releaseMissing(capturedTouches, keySender());
    }
#else
    void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        // A different finger can open a popup and end the previous capture.
        releaseKey();
        IVKeyboardControl::OnMouseDown(x, y, mod);
    }

    void releaseUncapturedTouches()
    {
        if (mLastTouchedKey >= 0 && !GetUI()->ControlIsCaptured(this))
            releaseKey();
    }
#endif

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
#ifdef OS_IOS
        moveTouch(x, y, mod.touchID);
#else
        // A focus change may have released the key before the drag ended.
        if (mLastTouchedKey >= 0)
            IVKeyboardControl::OnMouseDrag(x, y, dx, dy, mod);
#endif
    }

    void OnResize() override
    {
        // IGraphics drops capture on resize without sending a cancellation.
        // A layout pass alone can also call OnResize while still playing.
        if (!GetUI()->ControlIsCaptured(this))
            releaseKey();
        IVKeyboardControl::OnResize();
    }

    void releaseKey()
    {
#ifdef OS_IOS
        touches.releaseMissing({}, keySender());
#else
        OnMouseUp(0, 0, {});
#endif
    }

#ifdef OS_IOS
private:
    using TouchID = iplug::igraphics::ITouchID;
    KeyboardTouches touches;
    std::vector<TouchID> capturedTouches;

    // Use the base keyboard's laid-out geometry and give black keys priority.
    int keyAt(float x, float y) const
    {
        mRECT.GetPadded(-2.f).Constrain(x, y);
        const int count = mMaxNote - mMinNote + 1;
        const float blackWidth = mWKWidth * (count > 1 ? mBKWidthRatio : 1.f);
        const float blackBottom = mRECT.T + mRECT.H() * mBKHeightRatio;
        for (bool black : {true, false})
            for (int key = 0; key < count; ++key)
            {
                if (mIsBlackKeyList.Get()[key] != black)
                    continue;
                const float left = mKeyXPos.Get()[key];
                if (iplug::igraphics::IRECT(left, mRECT.T, left + (black ? blackWidth : mWKWidth),
                                            black ? blackBottom : mRECT.B).Contains(x, y))
                    return key;
            }
        return -1;
    }

    void sendKey(int key, int velocity)
    {
        iplug::IMidiMsg msg;
        const int note = GetMidiNoteNumberForKey(key);
        if (velocity > 0)
            msg.MakeNoteOnMsg(note, velocity, 0);
        else
            msg.MakeNoteOffMsg(note, 0);
        SetKeyIsPressed(key, velocity > 0);
        GetDelegate()->SendMidiMsgFromUI(msg);
    }

    void moveTouch(float x, float y, TouchID id)
    {
        const int key = keyAt(x, y);
        int velocity = 0;
        if (key >= 0)
        {
            const float height = mRECT.H() * (mIsBlackKeyList.Get()[key] ? mBKHeightRatio : 1.f);
            const float position = (y - mRECT.T) / (0.95f * height);
            velocity = std::clamp(static_cast<int>(std::clamp(position, 0.f, 1.f) * 127.f), 1, 127);
        }
        touches.move(id, key, velocity, keySender());
    }
#endif
};
}
