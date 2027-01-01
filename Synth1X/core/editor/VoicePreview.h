#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace synth1x::editor
{
struct UnisonPreview
{
    int count{};
    std::array<float,8> pan{},cents{};
    float extent{50.f}; // Fixed half-semitone scale keeps detune changes visible.
};

inline float unisonDetuneCents(float detune)
{
    const auto width=[](float dial) { return 100.f*std::expm1(2.f*dial/127.f)/std::expm1(2.f); };
    detune=std::clamp(detune,0.f,127.f);
    const float low=std::floor(detune);
    return std::lerp(width(low),width(low+1),detune-low);
}

// Plot the configured group, independently of how many cores are sounding.
inline UnisonPreview unisonPreview(int count,float detune,float spread,int pitch)
{
    UnisonPreview result;
    result.count=std::clamp(count,1,8);
    if(result.count==1) return result;
    const float span=unisonDetuneCents(detune);
    const float pan=(std::clamp(spread,0.f,127.f)-64.f)/64.f;
    const float transpose=(std::clamp(pitch,0,48)-24)*100.f;
    result.extent+=std::abs(transpose);
    for(int i=0;i<result.count;++i)
    {
        const float position=float(i)/(result.count-1)-.5f;
        result.pan[i]=2.f*position*pan;
        result.cents[i]=position*span+(i%2 ? transpose : 0.f);
    }
    return result;
}

struct ArpeggiatorPreview
{
    int count{};
    std::array<float,22> level{}; // Four octaves of a triad, up and down without repeated endpoints.
    float gate{};
};

inline ArpeggiatorPreview arpeggiatorPreview(int pattern,int range,float gate)
{
    // A held C-E-G illustrates a whole cycle. Random uses a fixed example
    // so redraws never depend on the instrument's random stream.
    constexpr int chord[]{0,4,7};
    constexpr int example[]{0,7,3,10,5,2,8,11,4,9,1,6};
    const int octaves=1+std::clamp(range,0,3);
    const int notes=3*octaves;
    const int cycle=2*(notes-1);
    ArpeggiatorPreview result;
    result.count=pattern==1 ? std::max(12,cycle) : 12;
    result.gate=std::round(std::clamp(gate,0.f,127.f))/127.f;
    for(int i=0;i<result.count;++i)
    {
        int note=i%notes;
        if(pattern==1) note=std::min(i%cycle,cycle-i%cycle);
        if(pattern==3) note=(2+notes-i%notes)%notes; // Start in the held octave, then wrap.
        if(pattern==4) note=example[i]%notes;
        result.level[i]=float(chord[note%3]+12*(note/3))/(7+12*(octaves-1));
    }
    return result;
}
}
