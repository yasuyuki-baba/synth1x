#pragma once
#include "EnvelopePreview.h"
#include "FilterPreview.h"
#include "VoicePreview.h"

namespace synth1x::editor
{
// A missing axis never participates in an edit or a host automation gesture.
struct PreviewHandle
{
    struct Axis
    {
        int parameter=-1;
        float travel{};
        double edge=-1.;

        // Both nonlinear displays interpolate a monotonic set of dial knots.
        // Locate the same interval and invert just its linear interpolation.
        static double normalized(float level,auto knot)
        {
            if(level<=knot(0)) return 0;
            if(level>=knot(127)) return 1;
            int lo=0,hi=127;
            while(hi-lo>1)
            {
                const int mid=(lo+hi)/2;
                if(knot(mid)<level) lo=mid;
                else hi=mid;
            }
            const float low=knot(lo);
            return (lo+(level-low)/(knot(hi)-low))/127.;
        }

        // Keep off-center grabs relative and restore the exact starting
        // value when the pointer returns, even on a nonlinear scale.
        double value(double start,float movement) const
        {
            if(!movement || !travel) return start;
            const float delta=movement/travel;
            if(parameter==27)
            {
                const float level=EnvelopePreview::sustainLevel(true,float(start*127));
                return normalized(level+delta,ampSustainLevel);
            }
            if(parameter==75)
                return normalized(unisonDetuneCents(float(start*127))+100*delta,unisonDetuneCents);
            if(parameter==93 || parameter==94)
            {
                // The host accepts legacy source words beyond the useful count.
                const double limit=parameter==93 ? 8. : 32.;
                const double count=parameter==94 && start==0 ? limit : std::clamp(std::round(start*127.),1.,limit);
                const double next=std::clamp(std::round(count+delta*(limit-1)),1.,limit);
                return next==count ? start : next/127.;
            }
            // Pull a clipped ENV marker back from the visible boundary.
            if(edge>=0 && (edge-start)*delta>0) start=edge;
            return std::clamp(start+delta,0.,1.);
        }
    };
    Axis horizontal{},vertical{};
    explicit operator bool() const { return horizontal.parameter>=0 || vertical.parameter>=0; }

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
