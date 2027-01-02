#pragma once

#include "FractionalDial.h"
#include "CompatibleControlCurve.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace synth1x::dsp
{
    // Win64 CVCO 0x3e0c0 / 0x3e3d0 and controller loop 0x3dd20.
    // Pitch offsets use128 units per octave, including endpoint quantization.
    struct Portamento
    {
        float seconds {};
        int duration {},elapsed {},segment {},span {},note {},threshold {};
        float offset {},delta {};

        // Project the continuous trajectory independently of the compatibility
        // receiver. Retriggers retain its fractional position, even at a native zero.
        struct Sweep
        {
            float distance {};
            int elapsed {},duration {};
            bool active(int frame) const noexcept {return distance!=0 && elapsed+frame<duration;}
            float at(double frame) const noexcept
            {
                if(elapsed+frame>=duration)return 0.f;
                const double t=(elapsed+frame)/duration;
                return float(distance*(1.-t)*std::exp(-4.*t));
            }
        } sweep;

        static float timeSeconds(int dial) noexcept
        {
            dial=std::clamp(dial,0,127);
            const float exponent=(static_cast<float>(dial)*(1.0f/127.0f)-1.0f)*2.5f;
            return static_cast<float>(std::exp(static_cast<double>(exponent))
                *static_cast<double>(dial)*(1.0/127.0)*2.5);
        }

        static float timeSeconds(float dial) noexcept
        {return interpolateDial(dial,[](int value){return timeSeconds(value);});}

        void setDuration(float value,int sampleRate) noexcept
        {
            const int previous=duration;
            seconds=value;
            duration=static_cast<int>(static_cast<float>(sampleRate)*value);
            if(previous!=0)
            {
                const auto rescale=[&](int n) {return static_cast<int>(static_cast<int64_t>(n)*duration/previous);};
                elapsed=std::min(duration,rescale(elapsed));
                span=std::max(32,rescale(span));
                threshold=rescale(threshold);
                sweep.elapsed=std::min(duration,rescale(sweep.elapsed));
            }
            else sweep.elapsed=elapsed=duration;
            sweep.duration=duration;
        }

        void setNote(int value,bool glide,int transpose=0) noexcept
        {
            const int old=std::clamp(note+transpose,0,128)*128/12;
            note=value;
            const int target=std::clamp(note+transpose,0,128)*128/12;
            sweep.distance=glide ? sweep.at(0.)+(old-target) : 0.f;
            sweep.elapsed=0;
            elapsed=0;
            if(!glide) {offset=delta=0;return;}
            offset+=old-target;
            delta=offset;
            segment=1;
            span=std::max(32,static_cast<int>(duration/std::max(1.0f,std::abs(delta)))/10);
            threshold=duration/10;
        }

        template<class Render>
        void render(int frames,Render&& consume)
        {
            sweep.elapsed=std::min(sweep.duration,sweep.elapsed+frames);
            while(frames>0)
            {
                if(elapsed>=duration || delta==0)
                {
                    offset=0;
                    consume(offset,frames);
                    return;
                }
                int index=elapsed/span;
                if(index!=segment)
                {
                    const float t=static_cast<float>(elapsed)/duration;
                    offset=compatibleControlCurve(delta,[&](int distance) {
                        return std::trunc((std::exp(-4.0f*t)*(1.0f-t))*distance);
                    });
                    if(elapsed>=threshold)
                    {
                        const float magnitude=std::max(1.0f,std::abs(delta));
                        const int tenth=duration/10,quarter=duration*25/100,later=duration*55/100;
                        if(threshold>=later) {threshold=duration;span=static_cast<int>(duration*9/magnitude);}
                        else if(threshold>=quarter) {threshold=later;span=static_cast<int>(duration/magnitude);}
                        else if(threshold>=tenth) {threshold=quarter;span=static_cast<int>(duration*2/magnitude)/5;}
                        else {threshold=tenth;span=static_cast<int>(duration/magnitude)/4;}
                        span=std::max(1,std::min(std::max(32,span),threshold-elapsed));
                        index=elapsed/span;
                    }
                    segment=index;
                }
                const int count=std::min(frames,(index+1)*span-elapsed);
                consume(offset,count);
                elapsed+=count;
                frames-=count;
            }
        }
    };
}
