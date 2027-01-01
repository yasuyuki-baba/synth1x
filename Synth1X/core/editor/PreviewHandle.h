#pragma once
#include "EnvelopePreview.h"
#include "FilterPreview.h"

namespace synth1x::editor
{
// Hit coordinates are relative to the plot's lower left. A missing axis
// never participates in an edit or a host automation gesture.
struct PreviewHandle
{
    struct Axis
    {
        int parameter=-1;
        float travel{};
        double edge=-1.;

        // Keep off-center grabs relative and restore the exact starting
        // value when the pointer returns, even on a nonlinear scale.
        double value(double start,float movement) const
        {
            if(!movement || !travel) return start;
            const float delta=movement/travel;
            if(parameter==27)
            {
                const float level=EnvelopePreview::sustainLevel(true,float(start*127));
                return EnvelopePreview::ampSustainDial(level+delta)/127.;
            }
            // Pull a clipped ENV marker back from the visible boundary.
            if(edge>=0 && (edge-start)*delta>0) start=edge;
            return std::clamp(start+delta,0.,1.);
        }
    };
    Axis horizontal{},vertical{};
    explicit operator bool() const { return horizontal.parameter>=0 || vertical.parameter>=0; }

    static PreviewHandle envelope(bool amp,const EnvelopePreview& env,float w,float h,
                                  float x,float y,float radius)
    {
        const int attack=amp ? 25 : 15;
        PreviewHandle result;
        const auto consider=[&](float u,float v,PreviewHandle handle) {
            const float distance=std::hypot(x-u*w,y-v*h);
            if(distance<=radius)
            {
                radius=distance;
                result=handle;
            }
        };
        consider(env.peak,1,{{attack,w*env.attackTravel}});
        consider(env.settled,env.hold,{{attack+1,w*env.decayTravel},{attack+2,h}});
        consider(env.keyOff,env.hold,{{},{attack+2,h}});
        consider(env.end,0,{{attack+3,w*env.releaseTravel}});
        return result;
    }

    static PreviewHandle response(const FilterSweep& sweep,float w,float h,float x,float y,float unit)
    {
        const float span=w*FilterSweep::position(16000.);
        const float cut=std::abs(x-span*sweep.base/1024.f);
        const float env=std::abs(x-span*sweep.peak/1024.f);
        const float radius=14*unit;
        // The labels above the plot stay independently accessible when
        // the two guides coincide. The visible guide then belongs to CUT.
        const bool label=y>h+4*unit && y<=h+18*unit;
        const float halfWidth=std::min(44*unit,w*.25f);
        const bool guide=y>=-radius && y<=h+4*unit;
        if((label && std::abs(x-w*.75f)<halfWidth) || (guide && env<cut && env<=radius))
        {
            const bool clipped=sweep.peak==0 || sweep.peak==1023;
            const double edge=clipped ? (63.+(sweep.peak-sweep.base)/16.)/127. : -1.;
            return {{21,span*127.f/64.f,edge}};
        }
        if((label && std::abs(x-w*.25f)<halfWidth) || (guide && cut<=radius))
            return {{19,span*1023.f/1024.f},{20,h}};
        return {};
    }
};
}
