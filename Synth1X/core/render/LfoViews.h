#pragma once
#include "../dsp/LfoBlock.h"
#include "../dsp/ReceiverControls.h"

namespace synth1x::render
{
    inline dsp::ReceiverLfoView receiverLfos(const dsp::LfoBlock* block,int start,
        const LfoSettings& first,const LfoSettings& second)
    {
        dsp::ReceiverLfoView view;
        view.receivers={{{first.on,first.dest},{second.on,second.dest}}};
        if(block!=nullptr)
        {
            const int offset=start-block->startSample;
            for(size_t slot=0;slot<2;++slot)
            {
                view.sineAmplitudeMute[slot]=block->sineAmplitudeMute[slot].data()+offset;
                view.values[slot]=block->controls[slot].data()+offset;
                view.remaining[slot]=block->controlRemaining[slot].data()+offset;
            }
            if(block->pulseProjectionActive)view.pulseEndpoints=block->pulseEndpoints.data()+2*offset;
            if(block->sharedPulseFactor)view.pulseWidths=block->pulseWidths.data()+offset*block->sharedPulseFactor;
            view.available=true;
        }
        return view;
    }
}
