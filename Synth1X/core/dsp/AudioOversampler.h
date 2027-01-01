#pragma once
#include "OversamplingStages.h"
#include <algorithm>
#include <array>
#include <bit>
#include <type_traits>

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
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
        return processFinalPair(values[0],values[1]);
    }
    Sample processFinalPair(Sample even,Sample odd) noexcept
    {
        if constexpr(extended)
            if(finalStage.enabled)return finalStage.process(even,odd);
        return last.decimate(even,odd);
    }
private:
#if SYNTH1X_STEREO_FIR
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

template<bool extended=false>
class StereoDownsampler
{
public:
    void setFactor(int next) noexcept
    {
        for(auto& channel:down)channel.setFactor(next);
    }
    void setExtendedFinalStage(bool enable) noexcept
    {
        for(auto& channel:down)channel.setExtendedFinalStage(enable);
    }
    void reset() noexcept
    {
        for(auto& channel:down)channel.reset();
    }

    std::array<float,2> process(const float* left,const float* right) noexcept
    {
#if SYNTH1X_STEREO_FIR
        if(down[0].getFactor()==2)
            return processPair({StereoFloat(left[0],right[0]),StereoFloat(left[1],right[1])});
        std::array<StereoFloat,16> frames;
        for(int i=0;i<down[0].getFactor();++i)frames[i]=StereoFloat(left[i],right[i]);
        return process(frames);
#else
        std::array<float,16> first{},second{};
        std::copy_n(left,down[0].getFactor(),first.begin());
        std::copy_n(right,down[1].getFactor(),second.begin());
        return process(first,second);
#endif
    }
#if SYNTH1X_STEREO_FIR
    std::array<float,2> processPair(const std::array<StereoFloat,2>& frames) noexcept
    {
        return down[0].processFinalPair(frames[0],frames[1]).read();
    }
    std::array<float,2> process(const std::array<StereoFloat,16>& frames) noexcept
    {
        return down[0].process(frames).read();
    }
private:
    // A SIMD channel carries both sides of the stereo frame.
    std::array<OversamplingDownsampler<StereoFloat,extended>,1> down;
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

// One update per voice span. A silent VCA flag alone cannot establish
// that every input word is +0, especially during a held note.
class VoiceDecimationTail
{
public:
    bool skip(const float* left,const float* right,int factor,int frames,bool silent) noexcept
    {
        if(silent)
        {
            uint32_t bits=0;
            for(int i=0;i<frames*factor;++i)
                bits|=std::bit_cast<uint32_t>(left[i])|std::bit_cast<uint32_t>(right[i]);
            if(bits==0)
            {
                if(!remaining)return true;
                remaining=std::max(0,remaining-frames);
                return false;
            }
        }
        // A linear-phase FIR spans twice its group delay. Allow the longest
        // cascade, including the extended 44.1 kHz stage, to drain completely.
        using Settings=OversamplingSettings;
        remaining=2*(Settings::decimationLatency(Settings::factors.back())+Settings::extendedVoiceDelay)+1;
        return false;
    }
private:
    int remaining{};
};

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
        if(left==0.0f && right==0.0f && linearTailDrained())return {};
        trackFiniteTail(left,right);
#if SYNTH1X_STEREO_FIR
        if(factor==2)return down.processPair(firstStage.process(StereoFloat(left,right)));
#endif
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
#if SYNTH1X_STEREO_FIR
        firstStage.reset();
        for(auto& stage:pairedStages)stage.reset();
#else
        for(auto& channel:up)
            for(auto& stage:channel)stage.reset();
#endif
    }
#if SYNTH1X_STEREO_FIR
    std::array<StereoFloat,16> upsample(StereoFloat input) noexcept
    {
        std::array<StereoFloat,16> values{};
        if(factor==1)
        {
            values[0]=input;
            return values;
        }
        const auto first=firstStage.process(input);
        values[0]=first[0];
        values[factor/2]=first[1];
        for(int stride=factor/2,stage=0;stride>1;stride/=2,++stage)
        {
            for(int i=0;i<factor;i+=2*stride)
            {
                const auto frames=pairedStages[stage].process(values[i],values[i+stride]);
                for(int j=0;j<4;++j)values[i+j*(stride/2)]=frames[j];
            }
        }
        return values;
    }
#else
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
#endif
    template<class Kernel> std::array<float,2> processFrame(float left,float right,Kernel&& kernel) noexcept
    {
#if SYNTH1X_STEREO_FIR
        auto values=upsample(StereoFloat(left,right));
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
#if SYNTH1X_STEREO_FIR
    UpsamplingStage<StereoFloat> firstStage;
    std::array<StereoUpsamplingPair,3> pairedStages;
#else
    std::array<std::array<AudioUpsamplingStage,4>,2> up;
#endif
    StereoAudioDownsampler down;
};
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
