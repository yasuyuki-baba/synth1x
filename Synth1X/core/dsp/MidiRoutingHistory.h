#pragma once
#include "../midi/ControllerChoices.h"
#include <array>

namespace synth1x::dsp
{
    // Native full-load MIDI source -> sensitivity -> destination dispatches,
    // Win64 RVA37a10/379b0/378c0. Controllers are at their initial zero value.
    // Getter dials and retained destinations are deliberately distinct.
    class MidiRoutingHistory
    {
    public:
        std::array<int,2> load(const std::array<int,4>& controls) noexcept
        {
            return load(controls,[](int){});
        }

        template <typename Dispatch>
        std::array<int,2> load(const std::array<int,4>& controls,Dispatch&& observe) noexcept
        {
            std::array<int,2> rateCalls {};
            auto dispatch = [&](int destination) {
                observe(destination);
                if (destination == 43) ++rateCalls[0];
                if (destination == 48) ++rateCalls[1];
            };
            for (size_t route = 0; route < destinations.size(); ++route)
            {
                auto& destination = destinations[route];
                // Invalid source/destination choices return before touching
                // runtime state; sensitivity always re-dispatches an old route.
                if (validSource(controls[route*2])) dispatch(destination);
                dispatch(destination);
                if (validDestination(controls[route*2+1]))
                {
                    dispatch(destination);
                    destination = controls[route*2+1];
                    dispatch(destination);
                }
            }
            return rateCalls;
        }

        static bool validSource(int value) noexcept
        { return synth1x::midi::findMidiRouteId(synth1x::midi::midiSources, value).has_value(); }

        static bool validDestination(int value) noexcept
        { return synth1x::midi::findMidiRouteId(synth1x::midi::midiDestinations, value).has_value(); }

        std::array<int,2> destinations {{-1,-1}};
    };
}
