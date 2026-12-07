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
        for(;i<firstEnd;i+=2,index-=2)
            result+=Sample(h[i])*history[index];
        index+=65;
        for(;i<65;i+=2,index-=2)
            result+=Sample(h[i])*history[index];
        return result;
    }
    std::array<Sample,2> processAdjacentOutputs(const Sample* input) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED && defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto wrap=[](int index) noexcept {return index>=65 ? index-65 : index;};
        // The third push replaces the first output's oldest odd tap.
        const auto oldest=history[wrap(head+3)];
        push(input[0]);
        push(input[1]);
        push(input[2]);

        const auto& h=coefficients();
        const Sample center=h[32];
        Sample first=center*history[wrap(head+31)];
        Sample second=center*history[wrap(head+33)];
        // The second output's odd reads are shifted by one tap. Each read
        // supplies the first output now and the second output on the next tap.
        auto later=history[wrap(head+64)];
        int index=wrap(head+62);
        const int firstEnd=std::min(63,(index & ~1)+3);
        int i=1;
        const auto accumulate=[&](int tap,int position) {
            const auto earlier=history[position];
            const Sample weight=h[tap];
            first+=weight*earlier;
            second+=weight*later;
            later=earlier;
        };
        for(;i<firstEnd;i+=2,index-=2)accumulate(i,index);
        index+=65;
        for(;i<63;i+=2,index-=2)accumulate(i,index);
        const Sample last=h[63];
        first+=last*oldest;
        second+=last*later;
        push(input[3]);
        return {first,second};
    }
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
            output+=(recent[-i]+recent[-(taps-1-i)])*Sample(weights[i]);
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

template<class Sample,bool extended=false>
class OversamplingDownsampler
{
public:
    void setFactor(int next) noexcept
    { if(OversamplingSettings::valid(next) && next!=factor){factor=next;reset();} }
    int getFactor() const noexcept { return factor; }
    void setExtendedFinalStage(bool enable) noexcept
    {
        if constexpr(extended)
            if(finalStage.enabled!=enable){finalStage.enabled=enable;reset();}
    }
    void reset() noexcept
    {
        for(auto& stage:stages)stage.reset();
        if constexpr(extended)finalStage.reset();
    }
    Sample process(const std::array<Sample,16>& input) noexcept
    {
        if(factor==1)return input[0];
        auto values=input;
        int count=factor;
        for(int stage=0;count>1;++stage,count/=2)
        {
            if constexpr(extended)
                if(count==2 && finalStage.enabled)return finalStage.process(values[0],values[1]);
#if SYNTH1X_STEREO_UNFUSED
            if constexpr(std::is_same_v<Sample,StereoFloat>)
            {
                if(count>=4)
                {
                    for(int i=0;i<count/2;i+=2)
                    {
                        const auto pair=stages[stage].processAdjacentOutputs(values.data()+i*2);
                        values[i]=pair[0];
                        values[i+1]=pair[1];
                    }
                    continue;
                }
            }
#endif
            for(int i=0;i<count/2;++i)
            {
                // Phase zero keeps the total delay an integral host-frame count.
                stages[stage].push(values[i*2]);
                const Sample output=stages[stage].value();
                stages[stage].push(values[i*2+1]);values[i]=output;
            }
        }
        return values[0];
    }
private:
    int factor=1;
    std::array<OversamplingFir<Sample>,4> stages;
    struct NoExtendedStage {};
    [[no_unique_address]] std::conditional_t<extended,ExtendedFinalStage<Sample>,NoExtendedStage> finalStage;
};

using AudioDownsampler=OversamplingDownsampler<float>;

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
            odd+=Sample(weights[2*i+1])*history[head+i];
        return {even,odd};
    }
private:
    // Mirror the ring so the 32-tap phase reads one contiguous span.
    std::array<Sample,64> history{};
    int head=0;
};

using AudioUpsamplingStage=UpsamplingStage<float>;

template<bool extended=false>
class StereoDownsampler
{
public:
    void setFactor(int next) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        down.setFactor(next);
#else
        for(auto& channel:down)channel.setFactor(next);
#endif
    }
    void setExtendedFinalStage(bool enable) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        down.setExtendedFinalStage(enable);
#else
        for(auto& channel:down)channel.setExtendedFinalStage(enable);
#endif
    }
    void reset() noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        down.reset();
#else
        for(auto& channel:down)channel.reset();
#endif
    }
    std::array<float,2> process(const float* left,const float* right) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        std::array<StereoFloat,16> frames;
        for(int i=0;i<down.getFactor();++i)frames[i]=StereoFloat(left[i],right[i]);
        return process(frames);
#else
        std::array<float,16> first{},second{};
        std::copy_n(left,down[0].getFactor(),first.begin());
        std::copy_n(right,down[1].getFactor(),second.begin());
        return process(first,second);
#endif
    }
#if SYNTH1X_STEREO_UNFUSED
    std::array<float,2> process(const std::array<StereoFloat,16>& frames) noexcept
    {
        return down.process(frames).read();
    }
private:
    OversamplingDownsampler<StereoFloat,extended> down;
#else
    std::array<float,2> process(const std::array<float,16>& left,
                               const std::array<float,16>& right) noexcept
    {
        return {down[0].process(left),down[1].process(right)};
    }
private:
    std::array<OversamplingDownsampler<float,extended>,2> down;
#endif
};

using StereoAudioDownsampler=StereoDownsampler<>;
using VoiceAudioDownsampler=StereoDownsampler<true>;

class StereoOversampler
{
public:
    void setFactor(int next) noexcept
    {
        if(!OversamplingSettings::valid(next) || next==factor)return;
        factor=next;
        silentLinearFrames=0;
        resetUpsamplers();
        down.setFactor(next);
    }
    int getFactor() const noexcept { return factor; }
    void reset() noexcept
    {
        silentLinearFrames=0;
        resetUpsamplers();
        down.reset();
    }

    std::array<float,2> processLinear(float left,float right) noexcept
    {
        // Each linear-phase FIR has a finite span of twice its group delay.
        // Drain both FIR chains before skipping all-zero input frames.
        if(left==0.0f && right==0.0f)
        {
            if(linearTailDrained())return {};
            ++silentLinearFrames;
        }
        else silentLinearFrames=0;
        return processFrame(left,right,LinearKernel{});
    }

    bool linearTailDrained() const noexcept { return silentLinearFrames==finiteTailFrames(); }

    template<class Kernel> std::array<float,2> processWithoutKernelTail(float left,float right,Kernel&& kernel) noexcept
    {
        trackFiniteTail(left,right);
        return processFrame(left,right,kernel);
    }

    template<class Kernel> std::array<float,2> process(float left,float right,Kernel&& kernel) noexcept
    {
        silentLinearFrames=0;
        return processFrame(left,right,kernel);
    }

private:
    int finiteTailFrames() const noexcept { return 4*OversamplingSettings::decimationLatency(factor)+1; }
    void trackFiniteTail(float left,float right) noexcept
    {
        if(left!=0.0f || right!=0.0f)silentLinearFrames=0;
        else if(!linearTailDrained())++silentLinearFrames;
    }

    struct LinearKernel { void operator()(float*,float*,int) const noexcept {} };
    void resetUpsamplers() noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        for(auto& stage:up)stage.reset();
#else
        for(auto& channel:up)for(auto& stage:channel)stage.reset();
#endif
    }
    template<class Sample>
    std::array<Sample,16> upsample(Sample input,std::array<UpsamplingStage<Sample>,4>& stages) noexcept
    {
        std::array<Sample,16> values{};
        if(factor==2)
        {
            const auto pair=stages[0].process(input);
            values[0]=pair[0];
            values[1]=pair[1];
            return values;
        }
        values[0]=input;
        // Start with the input on the final sample grid. Each stage fills
        // the gaps in order, so it cannot overwrite the next input.
        for(int stride=factor,stage=0;stride>1;stride/=2,++stage)
        {
            for(int i=0;i<factor;i+=stride)
            {
                const auto pair=stages[stage].process(values[i]);
                values[i]=pair[0];
                values[i+stride/2]=pair[1];
            }
        }
        return values;
    }
    template<class Kernel> std::array<float,2> processFrame(float left,float right,Kernel&& kernel) noexcept
    {
#if SYNTH1X_STEREO_UNFUSED
        auto values=upsample(StereoFloat(left,right),up);
        if constexpr(!std::is_same_v<std::remove_cvref_t<Kernel>,LinearKernel>)
        {
            // Existing nonlinear effects still receive their planar buffers.
            std::array<float,16> first{},second{};
            for(int i=0;i<factor;++i)
            {
                const auto frame=values[i].read();
                first[i]=frame[0];second[i]=frame[1];
            }
            kernel(first.data(),second.data(),factor);
            for(int i=0;i<factor;++i)values[i]=StereoFloat(first[i],second[i]);
        }
        return down.process(values);
#else
        auto first=upsample(left,up[0]);
        auto second=upsample(right,up[1]);
        kernel(first.data(),second.data(),factor);
        return down.process(first,second);
#endif
    }
    int factor=1;
    int silentLinearFrames=0;
#if SYNTH1X_STEREO_UNFUSED
    std::array<UpsamplingStage<StereoFloat>,4> up;
#else
    std::array<std::array<AudioUpsamplingStage,4>,2> up;
#endif
    StereoAudioDownsampler down;
};
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
