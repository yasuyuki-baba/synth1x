#pragma once
#include <algorithm>

namespace synth1x::host
{
// iPlug2 subtracts the render timestamp from each AU event's sample time.
// Deliver late events at the first available sample, preserving their order.
constexpr int auv3MidiOffset(int offset) noexcept
{
    return std::max(0, offset);
}
}
