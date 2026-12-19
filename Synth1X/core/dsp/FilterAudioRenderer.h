#pragma once
#include "Filter.h"

namespace synth1x::dsp
{
    struct FilterAudioSettings
    {
        int type {};
        float resonance {},saturation {};
        bool bypass {};
    };
    struct FilterAudioInput
    {
        float signal {};
        float cutoffIndex {};
    };
    struct FilterAudioRenderer
    {
        static void configure(Filter& filter,const FilterAudioSettings& config)
        {
            filter.configure(config.type,config.resonance,config.saturation);
        }
        static float process(Filter& filter,const FilterAudioSettings& config,const FilterAudioInput& input)
        {
            return config.bypass ? input.signal : filter.process(input.signal,input.cutoffIndex);
        }
    };
}
