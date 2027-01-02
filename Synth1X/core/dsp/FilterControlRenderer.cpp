#include "FilterControlRenderer.h"

namespace synth1x::dsp
{
    void FilterControlRenderer::renderProjected(const FilterControlSettings& config,const ReceiverLfoView& lfos,
        FilterEnvelope& envelope,CutoffControl& cutoff,float keyboardOffset,float unisonOffset,
        int count,VoiceControlBuffer& indices,VoiceControlBuffer& starts,const float* endpoints)
    {
        const auto curve=envelope.filterCurve();
        int settledFrom=count;
        renderSegments(config,lfos,envelope,cutoff,keyboardOffset,unisonOffset,count,
            [&](int position,int samples,float index,float) {
                if(cutoff.isSettled())settledFrom=std::min(settledFrom,position);
                else
                {
                    std::fill_n(indices.data()+position,samples,index);
                    std::fill_n(starts.data()+position,samples,-1.f);
                }
            });
        if(settledFrom==count)return;
        // Keep the native edit slew, then use one analytic envelope value
        // per host frame. Only discontinuous LFO edges need a new start.
        const auto at=[&](float level,float lfo) {
            return CutoffControl::target(config.cutoffIndex,keyboardOffset,unisonOffset,level,lfo,0);
        };
        float level=curve.levelAt(settledFrom);
        float start=at(level,endpoints ? endpoints[2*settledFrom] : 0.f);
        for(int i=settledFrom;i<count;++i)
        {
            if(endpoints && i>settledFrom && endpoints[2*i]!=endpoints[2*i-1])
                start=at(level,endpoints[2*i]);
            starts[i]=start;
            level=curve.levelAt(i+1.);
            indices[i]=start=at(level,endpoints ? endpoints[2*i+1] : 0.f);
        }
    }
}
