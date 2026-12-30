#pragma once
#include "IGraphics.h"
#include "IVKeyboardControl.h"
#ifdef OS_IOS
#include <algorithm>
#include <unordered_map>
#include <vector>
#endif

namespace synth1x::editor::native
{
class ScreenKeyboardControl final : public iplug::igraphics::IVKeyboardControl
{
public:
    using IVKeyboardControl::IVKeyboardControl;

#ifdef OS_IOS
    void OnInit() override
    {
        IVKeyboardControl::OnInit();
        SetWantsMultiTouch();
    }

    void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        // IGraphics already captured this new touch. UIKit may have reused an
        // ID whose previous press lost capture before the next idle update.
        endTouch(mod.touchID);
        releaseUncapturedTouches();
        activeTouches.try_emplace(mod.touchID, -1);
        moveTouch(x, y, mod.touchID);
    }

    void OnMouseUp(float, float, const iplug::igraphics::IMouseMod& mod) override
    {
        endTouch(mod.touchID);
    }

    void OnTouchCancelled(float, float, const iplug::igraphics::IMouseMod& mod) override
    {
        endTouch(mod.touchID);
    }

    void releaseUncapturedTouches()
    {
        // A popup can clear IGraphics capture without sending a cancellation.
        if (activeTouches.empty())
            return;
        capturedTouches.clear();
        GetUI()->GetTouches(this, capturedTouches);
        for (auto touch = activeTouches.begin(); touch != activeTouches.end();)
        {
            const auto id = touch->first;
            ++touch;
            if (std::find(capturedTouches.begin(), capturedTouches.end(), id) == capturedTouches.end())
                endTouch(id);
        }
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
        while (!activeTouches.empty())
            endTouch(activeTouches.begin()->first);
#else
        OnMouseUp(0, 0, {});
#endif
    }

#ifdef OS_IOS
private:
    using TouchID = iplug::igraphics::ITouchID;
    std::unordered_map<TouchID, int> activeTouches;
    std::vector<TouchID> capturedTouches;

    bool keyIsHeld(int key) const
    {
        return std::any_of(activeTouches.begin(), activeTouches.end(),
                           [key](const auto& touch) { return touch.second == key; });
    }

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
        const auto touch = activeTouches.find(id);
        if (touch == activeTouches.end())
            return;

        const int oldKey = touch->second;
        const int newKey = keyAt(x, y);
        if (oldKey == newKey)
            return;

        const bool alreadyHeld = keyIsHeld(newKey);
        touch->second = newKey;
        if (oldKey >= 0 && !keyIsHeld(oldKey))
            sendKey(oldKey, 0);
        if (newKey >= 0 && !alreadyHeld)
        {
            const float height = mRECT.H() * (mIsBlackKeyList.Get()[newKey] ? mBKHeightRatio : 1.f);
            const float position = (y - mRECT.T) / (0.95f * height);
            sendKey(newKey, std::clamp(static_cast<int>(std::clamp(position, 0.f, 1.f) * 127.f), 1, 127));
        }
    }

    void endTouch(TouchID id)
    {
        const auto touch = activeTouches.find(id);
        if (touch == activeTouches.end())
            return;
        const int key = touch->second;
        activeTouches.erase(touch);
        if (key >= 0 && !keyIsHeld(key))
            sendKey(key, 0);
    }
#endif
};
}
