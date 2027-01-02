#include "FilterControlRenderer.h"

namespace synth1x::dsp
{
    void FilterControlRenderer::renderProjected(const FilterControlSettings& config,const ReceiverLfoView& lfos,
        FilterEnvelope& envelope,CutoffControl& cutoff,float keyboardOffset,float unisonOffset,
        int count,VoiceControlBuffer& indices,VoiceControlBuffer& starts,const float* endpoints)
    {
        float previous=envelope.signedLevel();
        const auto at=[&](float level,float modulation) {
            return CutoffControl::target(config.cutoffIndex,keyboardOffset,unisonOffset,level,modulation,0);
        };
        renderSegments(config,lfos,envelope,cutoff,keyboardOffset,unisonOffset,count,
            [&](int position,int samples,float index,float level) {
                if(!cutoff.isSettled())
                {
                    // Live edits retain the receiver's own trajectory until its clock settles.
                    std::fill_n(indices.data()+position,samples,index);
                    std::fill_n(starts.data()+position,samples,-1.f);
                    previous=level;
                    return;
                }

                // Bound the distance between expensive cutoff mappings. Never
                // extend an envelope edge or interpolate across a jump in the LFO.
                constexpr int maxSpan=4;
                const int end=position+samples;
                float start=at(previous,endpoints[2*position]);
                while(position<end)
                {
                    const int limit=previous==level ? std::min(position+maxSpan,end) : position+1;
                    int next=position+1;
                    while(next<limit && endpoints[2*next-1]==endpoints[2*next])++next;
                    const float target=at(level,endpoints[2*next-1]);
                    const float step=(target-start)/(next-position);
                    for(int i=position;i<next;++i)
                    {
                        starts[i]=i==position ? start : indices[i-1];
                        indices[i]=i+1==next ? target : start+step*(i+1-position);
                    }
                    previous=level;
                    position=next;
                    if(position<end)
                        start=endpoints[2*position-1]==endpoints[2*position] ? target : at(level,endpoints[2*position]);
                }
            });
    }
}
