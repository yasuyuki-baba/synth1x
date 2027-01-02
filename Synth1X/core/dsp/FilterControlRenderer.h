#pragma once
#include "ReceiverControls.h"
#include "FilterEnvelope.h"
#include "CutoffControl.h"

namespace synth1x::dsp
{
    struct FilterControlSettings
    {
        bool enabled {},filterLfo {};
        float cutoffIndex {};
    };

    struct FilterControlRenderer
    {
        static void render(const FilterControlSettings& config,const ReceiverLfoView& lfos,
            FilterEnvelope& envelope,CutoffControl& cutoff,float keyboardOffset,float unisonOffset,
            int count,VoiceControlBuffer& indices)
        {
            if(!config.enabled)
            {
                std::fill_n(indices.data(),count,0);
                return;
            }
            renderSegments(config,lfos,envelope,cutoff,keyboardOffset,unisonOffset,count,
                [&](int position,int samples,float index,float) {
                    std::fill_n(indices.data()+position,samples,index);
                });
        }

        static void renderProjected(const FilterControlSettings& config,const ReceiverLfoView& lfos,
            FilterEnvelope& envelope,CutoffControl& cutoff,float keyboardOffset,float unisonOffset,
            int count,VoiceControlBuffer& indices,VoiceControlBuffer& starts,const float* endpoints);

    private:
        // Both rates must dispatch identical native segments to the envelope and edit slew.
        template<class Write>
        static void renderSegments(const FilterControlSettings& config,const ReceiverLfoView& lfos,
            FilterEnvelope& envelope,CutoffControl& cutoff,float keyboardOffset,float unisonOffset,
            int count,Write write)
        {
            int position=0;
            while(position<count)
            {
                int frames=count-position;float modulation=0;
                if(config.filterLfo && lfos.available)
                    for(size_t slot=0;slot<2;++slot)if(lfos.receivers[slot].enabled && lfos.receivers[slot].destination==LfoDestination::Filter)
                    {
                        modulation+=lfos.values[slot][position];
                        frames=std::min(frames,lfos.remaining[slot][position]);
                    }
                envelope.render(frames,[&](float target,int size) {
                    const float desired=CutoffControl::target(config.cutoffIndex,keyboardOffset,
                        unisonOffset,target,modulation,0);
                    cutoff.render(desired,size,[&](float index,int samples) {
                        write(position,samples,index,target);
                        position+=samples;
                    });
                });
            }
        }
    };
}
