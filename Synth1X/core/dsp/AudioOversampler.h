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
        // Clang can split multiply-adds in the unrolled body but fuse the
        // remainder. Keep rounding independent of the ring cursor after silence.
#if defined(__clang__) && !SYNTH1X_STEREO_UNFUSED
#pragma clang loop unroll(disable)
#endif
        for(;i<firstEnd;i+=2,index-=2)
            result+=Sample(h[i])*history[index];
        index+=65;
#if defined(__clang__) && !SYNTH1X_STEREO_UNFUSED
#pragma clang loop unroll(disable)
#endif
        for(;i<65;i+=2,index-=2)
            result+=Sample(h[i])*history[index];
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

#if SYNTH1X_STEREO_UNFUSED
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
        for(int i=0;i<32;++i)
            output+=odd[head+1+i].scaled(h[2*i+1]);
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
        last.reset();
        if constexpr(extended)finalStage.reset();
    }
    Sample process(const std::array<Sample,16>& input) noexcept
    {
        if(factor==1)return input[0];
        auto values=input;
        int count=factor;
        for(int stage=0;count>=4;++stage,count/=2)
        {
            for(int i=0;i<count/2;i+=2)
            {
                const auto pair=stages[stage].processAdjacentOutputs(values.data()+i*2);
                values[i]=pair[0];
                values[i+1]=pair[1];
            }
        }
        if constexpr(extended)
            if(finalStage.enabled)return finalStage.process(values[0],values[1]);
        return last.decimate(values[0],values[1]);
    }
private:
#if SYNTH1X_STEREO_UNFUSED
    using Stage=std::conditional_t<std::is_same_v<Sample,StereoFloat>,StereoDecimationStage,OversamplingFir<Sample>>;
#else
    using Stage=OversamplingFir<Sample>;
#endif
    int factor=1;
    std::array<Stage,3> stages;
    OversamplingFir<Sample> last;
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
