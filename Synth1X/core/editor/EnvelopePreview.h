#pragma once
#include "../patch/Synth1EnvelopeTime.h"

namespace synth1x::editor
{
// Lay out nominal envelope stages on a compressed time axis. Leave some
// space for even the fastest attack and for holding the key before release.
struct EnvelopePreview
{
    static constexpr float keyOff=.70f;
    static constexpr float attackTravel=.23f,decayTravel=.26f,releaseTravel=.246f;
    float peak,settled,hold,end;

    EnvelopePreview(bool amplifier,float attack,float decay,float sustain,float release)
    {
        peak=.037f+attackTravel*attack/127.f;
        settled=peak+.112f+decayTravel*decay/127.f;
        end=keyOff+.054f+releaseTravel*release/127.f;
        hold=sustainLevel(amplifier,sustain);
    }

    static float sustainLevel(bool amplifier,float sustain)
    {
        const int lower=int(sustain);
        return amplifier ? std::lerp(ampSustainLevel(lower),ampSustainLevel(lower+1),sustain-lower)
                         : sustain/127.f;
    }

    // Invert the same interpolated gain knots used by the amplifier plot.
    static float ampSustainDial(float level)
    {
        if(level<=0) return 0;
        if(level>=1) return 127;
        int lo=0,hi=127;
        while(hi-lo>1)
        {
            const int mid=(lo+hi)/2;
            if(ampSustainLevel(mid)<level) lo=mid;
            else hi=mid;
        }
        const float low=ampSustainLevel(lo);
        return lo+(level-low)/(ampSustainLevel(hi)-low);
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
