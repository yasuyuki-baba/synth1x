#pragma once
#include "PreviewHandle.h"
#include <span>

namespace synth1x::editor
{
// Position and full dial travel in fractions of this plot. Negative travel
// follows a falling pulse edge or the mirrored side of a unison pair.
struct PreviewPoint
{
    float u,v;
    PreviewHandle edit;

    PreviewPoint placed(float left,float bottom,float w,float h) const
    {
        auto mapping=edit;
        mapping.horizontal.travel*=w;
        mapping.vertical.travel*=h;
        return {left+u*w,bottom-v*h,mapping};
    }

    // Pick the closest visible control. At a tie the last painted point wins.
    static PreviewHandle nearest(std::span<const PreviewPoint> points,float x,float y,float radius)
    {
        PreviewHandle result;
        for(const auto& point:points)
        {
            const float distance=std::hypot(x-point.u,y-point.v);
            if(distance<=radius)
            {
                radius=distance;
                result=point.edit;
            }
        }
        return result;
    }

    static auto envelope(bool amp,const EnvelopePreview& env)
    {
        const int attack=amp ? 25 : 15;
        return std::array{
            PreviewPoint{env.peak,1,{{attack,env.attackTravel}}},
            PreviewPoint{env.settled,env.hold,{{attack+1,env.decayTravel},{attack+2,1}}},
            PreviewPoint{env.keyOff,env.hold,{{},{attack+2,1}}},
            PreviewPoint{env.end,0,{{attack+3,env.releaseTravel}}}
        };
    }

    static PreviewPoint pulse(float width)
    {
        return {.5f-.25f*std::clamp(width/127.f,.01f,1.f),.5f,{{8,-.25f}}};
    }

    static PreviewPoint lfo(int rateId,float rate,float amount)
    {
        return {rate/127.f,.5f+.46f*amount/127.f,{{rateId,1},{rateId+1,.46f}}};
    }

    static PreviewPoint unison(const UnisonPreview& voices,int index)
    {
        const float x=.5f+.5f*voices.pan[index],y=.5f+.5f*voices.cents[index]/voices.extent;
        if(voices.count<2 || (index!=0 && index!=voices.count-1)) return {x,y,{}};
        const float sign=index ? 1.f : -1.f;
        // Keep Detune usable even when Pitch compresses its visible range.
        const float travel=std::max(.25f,25.f/voices.extent);
        return {x,y,{{84,sign*127/128},{75,sign*travel}}};
    }

    static PreviewPoint effect(float type,float first,float second)
    {
        if(type==4) return {first/127.f,.5f,{{79,1}}};
        return {first/127.f,second/127.f,{{79,1},{80,1}}};
    }

    static PreviewPoint equalizer(float frequency,float level)
    {
        // Mark the peaking EQ controls on the logarithmic 20 Hz - 20 kHz
        // and +/-30 dB axes. The plotted response also includes Tone.
        const float span=std::log10(320.f)/3.f;
        return {std::log10(50.f/20.f)/3.f+span*frequency/127.f,
                .5f+(level-64.f)/127.f*(50.f/60.f),{{61,span},{62,50.f/60.f}}};
    }
};
}
