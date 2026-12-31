#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace synth1x::editor
{
// Three cycles of the same test tone, before and after processing at 48 kHz.
struct EffectWaveform
{
    static constexpr int steps=512;
    std::array<float,steps+1> input,output;
    float peak{};

    EffectWaveform(int type,float first,float second,float third);
};

// Frozen responses at the two ends of the phaser sweep.
class PhaserPreview
{
public:
    PhaserPreview(int type,float depth,float rate,float feedback);
    double decibels(double hz,bool upper) const;
    float rateHz;
private:
    int pairs;
    double low,high,gain;
};

// Nominal tap positions at 48 kHz, before the four-voice stereo mix.
struct ChorusPreview
{
    int voices;
    float delayMs,excursionMs,rateHz,feedbackGain,wet;

    ChorusPreview(int type,float time,float depth,float rate,float feedback,float level);
    float tapMs(int tap,float cycles) const;
};

// Nominal peak and one-pole tone curves. The readout uses the same dial
// scales. The preview deliberately has no dependency on host sample rate.
class EqualizerPreview
{
public:
    EqualizerPreview(float frequency,float level,float q,float tone)
    {
        centre=50.f*std::pow(320.f,frequency/127.f);
        quality=std::pow(10.f,q/127.f);
        const float power=std::pow(10.f,(level-64.f)*5.f/127.f);
        numerator=std::max(1.f,power);
        denominator=std::max(1.f,1.f/power);
        // Tone switches from low-pass to high-pass between dials 64 and 65.
        lowPass=200.f*std::pow(110.f,std::min(tone,64.f)/64.f);
        highPass=10.f*std::pow(800.f,std::max(tone-64.f,1.f)/64.f);
        blend=std::clamp(tone-64.f,0.f,1.f);
    }

    float decibels(float x) const
    {
        const float hz=20.f*std::pow(1000.f,x); // 20 Hz to 20 kHz
        const float offset=quality*(hz/centre-centre/hz);
        const float peak=(offset*offset+numerator)/(offset*offset+denominator);
        const float low=hz/lowPass, high=highPass/hz;
        const float tone=std::lerp(1.f/(1.f+low*low),1.f/(1.f+high*high),blend);
        return 10.f*std::log10(peak*tone);
    }

private:
    float centre,quality,numerator,denominator,lowPass,highPass,blend;
};

struct DelayRepeat
{
    float left,right,level;
};

// A unit impulse on both inputs at a nominal 120 BPM. Scale the timeline to
// the final repeat. Actual tap times, including slews, have their own readout.
inline std::array<DelayRepeat,8> delayPreview(int type,float feedback,float mix,float time,float spread)
{
    constexpr int ticks[]{0,1,2,3,4,6,8,9,12,16,18,21,24,32,36,42,48,72,84,96};
    const auto interpolate=[](float dial,auto value) {
        const int index=int(std::floor(dial));
        return std::lerp(value(index),value(index+1),dial-index);
    };
    const float ms=interpolate(time,[&](int dial) {
        return std::max(.1f,ticks[std::clamp(dial,0,19)]*(500.f/24.f));
    });
    const float extra=interpolate(spread,[](int dial) {
        if(dial==64) return 0.f;
        const int distance=std::min(std::abs(dial-64),63);
        return (dial>64 ? .1f : -.1f)*std::pow(1000.f,distance/63.f);
    });
    const float left=ms+std::max(0.f,extra),right=ms+std::max(0.f,-extra);
    const float gain=std::clamp(feedback/127.f,0.f,.999f);
    float level=std::clamp((mix-1.f)/63.f,0.f,1.f);
    float l=0,r=0;
    std::array<DelayRepeat,8> repeats{};
    for(auto& repeat:repeats)
    {
        if(type==1) std::swap(l,r); // Cross swaps channels on each pass.
        l=(type==2 ? r : l)+left;
        r=(type==2 ? l : r)+right; // Ping-pong feeds R from the delayed L.
        repeat={l,r,level};
        level*=gain;
    }
    const float duration=std::max(l,r);
    for(auto& repeat:repeats)
    {
        repeat.left/=duration;
        repeat.right/=duration;
    }
    return repeats;
}
}
