#pragma once
#include "OversamplingSettings.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>
#include "StereoFloat.h"

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
inline const std::array<float,65>& oversamplingCoefficients() noexcept
{
    static const auto values=[] {
        std::array<float,65> h{};float sum=0;
        constexpr float pi=3.14159265358979323846f;
        for(int i=0;i<65;++i)
        {
            const int n=i-32;
            const float window=.42f-.5f*std::cos(2*pi*i/64)+.08f*std::cos(4*pi*i/64);
            const float tap=n==0 ? .5f : n%2==0 ? 0 : std::sin(.5f*pi*n)/(pi*n);
            h[i]=static_cast<float>(tap*window);sum+=h[i];
        }
        for(auto& tap:h)tap=static_cast<float>(tap/sum);
        return h;
    }();
    return values;
}

template<class Sample>
inline void addTap(Sample& sum,Sample sample,float weight) noexcept
{
    sum+=Sample(weight)*sample;
}

template<class Sample>
class OversamplingFir
{
public:
    OversamplingFir() noexcept { (void)coefficients(); }
    void reset() noexcept { history={};head=64; }
    void push(Sample value) noexcept { if(++head==65)head=0;history[head]=value; }
    Sample value() const noexcept
    {
#if SYNTH1X_STEREO_UNFUSED && defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto& h=coefficients();
        int center=head+33;
        if(center>=65)center-=65;
        Sample result=Sample(h[32])*history[center];
        int index=head-1;
        if(index<0)index+=65;
        // Split the odd taps at the ring boundary, retaining coefficient order.
        const int firstEnd=std::min(65,(index & ~1)+3);
        int i=1;
        // Clang can split multiply-adds in the unrolled body but fuse the
        // remainder. Keep rounding independent of the ring cursor after silence.
#if defined(__clang__) && !SYNTH1X_STEREO_UNFUSED
#pragma clang loop unroll(disable)
#endif
        for(;i<firstEnd;i+=2,index-=2)
            addTap(result,history[index],h[i]);
        index+=65;
#if defined(__clang__) && !SYNTH1X_STEREO_UNFUSED
#pragma clang loop unroll(disable)
#endif
        for(;i<65;i+=2,index-=2)
            addTap(result,history[index],h[i]);
        return result;
    }
    Sample decimate(Sample even,Sample odd) noexcept
    {
        // Phase zero keeps the delay an integral number of host frames.
        push(even);
        const Sample output=value();
        push(odd);
        return output;
    }
    std::array<Sample,2> processAdjacentOutputs(const Sample* input) noexcept
    { return {decimate(input[0],input[1]),decimate(input[2],input[3])}; }
    static const std::array<float,65>& coefficients() noexcept { return oversamplingCoefficients(); }
private:
    std::array<Sample,65> history{};
    int head=64;
};

using OversamplingFilter=OversamplingFir<float>;

template<class Sample>
class ExtendedFinalStage
{
    static constexpr int delay=32+2*OversamplingSettings::extendedVoiceDelay;
    static constexpr int taps=2*delay+1;

public:
    ExtendedFinalStage() noexcept { (void)coefficients(); }
    void reset() noexcept { history={};head=taps-1; }

    Sample process(Sample even,Sample odd) noexcept
    {
        push(even);
        const auto* recent=history.data()+head+taps;
        const auto& weights=coefficients();
        Sample output=recent[-delay]*Sample(weights[delay]);
        for(int i=1;i<delay;i+=2)
            addTap(output,recent[-i]+recent[-(taps-1-i)],weights[i]);
        push(odd);
        return output;
    }

    bool enabled=false;

private:
    static const std::array<float,taps>& coefficients() noexcept
    {
        static const auto weights=[] {
            std::array<float,taps> result{};
            constexpr double pi=3.14159265358979323846;
            double sum=0;
            for(int i=0;i<taps;++i)
            {
                const int n=i-delay;
                const double window=.42-.5*std::cos(2*pi*i/(taps-1))+.08*std::cos(4*pi*i/(taps-1));
                result[i]=static_cast<float>(n==0 ? .5 : n%2==0 ? 0 : std::sin(.5*pi*n)/(pi*n)*window);
                sum+=result[i];
            }
            for(auto& tap:result)tap=static_cast<float>(tap/sum);
            return result;
        }();
        return weights;
    }

    void push(Sample value) noexcept
    {
        if(++head==taps)head=0;
        history[head]=history[head+taps]=value;
    }

    // Mirroring keeps both sides of each symmetric pair contiguous at the wrap.
    std::array<Sample,taps*2> history{};
    int head=taps-1;
};

#if SYNTH1X_STEREO_FIR
// The four independent products can overlap. Keep each lane's additions in coefficient order.
inline void addOddTaps(StereoFramePair& sum,const StereoFramePair* history,const std::array<float,65>& weights) noexcept
{
    for(int i=0;i<32;i+=4)
    {
        addTap(sum,history[i],weights[2*i+1]);
        addTap(sum,history[i+1],weights[2*i+3]);
        addTap(sum,history[i+2],weights[2*i+5]);
        addTap(sum,history[i+3],weights[2*i+7]);
    }
}

// A half-band filter has one nonzero even tap (32). Delay the even
// frames by eight groups of four and keep only odd frames in the FIR.
class StereoDecimationStage
{
public:
    void reset() noexcept { *this=StereoDecimationStage{}; }
    std::array<StereoFloat,2> processAdjacentOutputs(const StereoFloat* input) noexcept
    {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto& h=oversamplingCoefficients();
        const int center=(head/2)%8;
        auto output=even[center].scaled(h[32]);
        even[center]={input[0],input[2]};

        // At tap 1 the outputs at frames 0 and 2 read frames -1 and 1.
        // Mirror the ring for a contiguous 32-tap read across the wrap.
        head=(head+30)&31;
        odd[head+1]=odd[head+33]={previous,input[1]};
        addOddTaps(output,odd.data()+head+1,h);
        odd[head]=odd[head+32]={input[1],input[3]};
        previous=input[3];
        return output.split();
    }
private:
    std::array<StereoFramePair,64> odd{};
    std::array<StereoFramePair,8> even{};
    StereoFloat previous;
    int head=0;
};
#endif

template<class Sample>
class UpsamplingStage
{
public:
    UpsamplingStage() noexcept { (void)OversamplingFilter::coefficients(); }
    void reset() noexcept { history={};head=0; }

    std::array<Sample,2> process(Sample input) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED && defined(__clang__)
#pragma clang fp contract(off)
#endif
        head=(head+31)&31;
        history[head]=history[head+32]=input*Sample(2.0f);
        const auto& weights=OversamplingFilter::coefficients();

        // In the zero-stuffed FIR, even output positions use only the center
        // tap. The other phase uses the odd taps in the original summation order.
        const Sample even=Sample(weights[32])*history[head+16]+Sample(0.0f);
        Sample odd=0.0f;
        for(int i=0;i<32;++i)
            addTap(odd,history[head+i],weights[2*i+1]);
        return {even,odd};
    }
private:
    // Mirror the ring so the 32-tap phase reads one contiguous span.
    std::array<Sample,64> history{};
    int head=0;
};

#if SYNTH1X_STEREO_FIR
// After the first stage two consecutive inputs are available together.
// Each tap processes L/R for both frames in the original summation order.
class StereoUpsamplingPair
{
public:
    void reset() noexcept { *this=StereoUpsamplingPair{}; }

    std::array<StereoFloat,4> process(StereoFloat a,StereoFloat b) noexcept
    {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto& weights=oversamplingCoefficients();
        a=a*StereoFloat(2.0f);
        b=b*StereoFloat(2.0f);
        head=(head+30)&31;
        history[head]=history[head+32]={a,b};
        history[head+1]=history[head+33]={previous,a};
        previous=b;

        const auto even=history[head+16].scaled(weights[32]).split();
        StereoFramePair odd;
        addOddTaps(odd,history.data()+head,weights);
        const auto interpolated=odd.split();
        return {even[0]+StereoFloat(0.f),interpolated[0],even[1]+StereoFloat(0.f),interpolated[1]};
    }
private:
    std::array<StereoFramePair,64> history{};
    StereoFloat previous;
    int head=0;
};
#endif

using AudioUpsamplingStage=UpsamplingStage<float>;
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
