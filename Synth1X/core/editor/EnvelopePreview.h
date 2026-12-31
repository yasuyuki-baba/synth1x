#pragma once
#include "../patch/Synth1EnvelopeTime.h"

namespace synth1x::editor
{
// Lay out nominal envelope stages on a compressed time axis. Leave some
// space for even the fastest attack and for holding the key before release.
struct EnvelopePreview
{
    static constexpr float keyOff=.70f;
    float peak,settled,hold,end;

    EnvelopePreview(bool amplifier,float attack,float decay,float sustain,float release)
    {
        peak=.037f+.23f*attack/127.f;
        settled=peak+.112f+.26f*decay/127.f;
        end=keyOff+.054f+.246f*release/127.f;
        const int lower=int(sustain);
        hold=amplifier ? std::lerp(ampSustainLevel(lower),ampSustainLevel(lower+1),sustain-lower)
                       : sustain/127.f;
    }

    float level(float x) const
    {
        const auto fall=[](float fraction) {
            const float t=std::expm1(fraction*std::log(9.f))/8.f;
            return (1.f-t)*std::exp(-8.f*t);
        };
        if(x<peak) return x/peak;
        if(x<settled) return hold+(1.f-hold)*fall((x-peak)/(settled-peak));
        if(x<keyOff) return hold;
        if(x<end) return hold*fall((x-keyOff)/(end-keyOff));
        return 0.f;
    }
};
}
