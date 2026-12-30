#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <unordered_map>

namespace synth1x::editor
{
// Each key sounds from its first touch until the last finger leaves it.
class KeyboardTouches
{
public:
    using ID = std::uintptr_t;

    bool empty() const { return keys.empty(); }

    template<class Send>
    void begin(ID id, Send send)
    {
        // The OS can reuse an ID after a popup dropped the previous capture.
        end(id, send);
        keys.emplace(id, -1);
    }

    template<class Send>
    void move(ID id, int key, int velocity, Send send)
    {
        const auto touch = keys.find(id);
        if (touch == keys.end() || touch->second == key) return;
        const int old = touch->second;
        const bool alreadyHeld = held(key);
        touch->second = key;
        if (old >= 0 && !held(old)) send(old, 0);
        if (key >= 0 && !alreadyHeld) send(key, velocity);
    }

    template<class Send>
    void end(ID id, Send send)
    {
        const auto touch = keys.find(id);
        if (touch == keys.end()) return;
        const int key = touch->second;
        keys.erase(touch);
        if (key >= 0 && !held(key)) send(key, 0);
    }

    template<class Send>
    void releaseMissing(std::span<const ID> captured, Send send)
    {
        for (auto touch = keys.begin(); touch != keys.end();)
        {
            const auto id = touch++->first;
            if (std::find(captured.begin(), captured.end(), id) == captured.end())
                end(id, send);
        }
    }

private:
    std::unordered_map<ID, int> keys;

    bool held(int key) const
    {
        return std::any_of(keys.begin(), keys.end(), [key](const auto& touch) { return touch.second == key; });
    }
};
}
