#include <gtest/gtest.h>
#include "dsp/FilterAudioRenderer.h"
#include "dsp/FilterControlRenderer.h"

#include <bit>
#include <cstdint>
#include <cmath>

using synth1x::dsp::FilterAudioRenderer;
using synth1x::dsp::FilterAudioSettings;

TEST(FilterPath, SelectedCompatibleKernelKeepsTheSameStateAcrossResonance112)
{
    for(double rate:{44100.,48000.,96000.})for(int mode=0;mode<=4;++mode)
    {
        synth1x::dsp::Filter selected,reference;
        selected.prepare({static_cast<float>(rate),64,1});reference.prepare({static_cast<float>(rate),64,1});
        for(int frame=0;frame<4096;++frame)
        {
            const float dial=110.+static_cast<double>(frame%512)/128.;
            const float envelope=static_cast<float>(std::sin(frame*.031))*.25f;
            const float input=static_cast<float>(std::sin(frame*.07))*.01f;
            const FilterAudioSettings settings{mode,dial/127.f,.125f};
            FilterAudioRenderer::configure(selected,settings);
            reference.configure(mode,dial/127.f,.125f);
            const float index=std::clamp(400.25f+1023.f*envelope*.25f+.5f,0.f,1023.f);
            EXPECT_EQ(FilterAudioRenderer::process(selected,settings,{input,index}),reference.process(input,index));
            if(frame%64==63){selected.finishNativeBlock();reference.finishNativeBlock();}
        }
        EXPECT_EQ(selected.readNativeMemory(),reference.readNativeMemory());
    }
}

TEST(FilterPath, CompatibleResonanceEditsAreContinuousAround112)
{
    for(double rate:{44100.,48000.,96000.})for(int mode=0;mode<=4;++mode)
    {
        synth1x::dsp::Filter seed;seed.prepare({static_cast<float>(rate),64,1});
        seed.configure(mode,112./127);
        for(int frame=0;frame<64;++frame)seed.process(frame==0 ? .5 : 0.,400.25f);
        auto exact=seed,lower=seed,upper=seed;
        lower.configure(mode,111.9999/127);
        upper.configure(mode,112.0001/127);
        const double expected=exact.process(.01,400.25f);
        EXPECT_NEAR(lower.process(.01,400.25f),expected,.00001);
        EXPECT_NEAR(upper.process(.01,400.25f),expected,.00001);
    }
}

TEST(FilterPath, RendererAndDirectCallsShareHistoryAcrossParameterChanges)
{
    for(int mode=0;mode<=4;++mode)
    {
        synth1x::dsp::Filter alternating,reference;
        alternating.prepare({44100,64,1});reference.prepare({44100,64,1});
        for(int frame=0;frame<1024;++frame)
        {
            const float cutoff=400.25f+(frame%64)*.125f;
            const float resonance=(frame%128)/127.f;
            const FilterAudioSettings settings{mode,resonance};
            FilterAudioRenderer::configure(alternating,settings);
            reference.configure(mode,resonance);
            const float input=frame%37==0 ? .01f : 0.f;
            const double actual=frame%2 ? alternating.process(input,cutoff) : FilterAudioRenderer::process(alternating,settings,{input,cutoff});
            EXPECT_EQ(actual,reference.process(input,cutoff));
        }
        EXPECT_EQ(alternating.readNativeMemory(),reference.readNativeMemory());
        alternating.reset();
        for(int frame=0;frame<64;++frame)EXPECT_EQ(alternating.process(0,0),0);
    }
}

TEST(FilterPath, LowRateCutoffSweepsStayFiniteWithoutChangingKernels)
{
    for(double rate:{8000.,16000.,22050.})for(int mode=0;mode<=4;++mode)
    for(double resonance:{0.,.5,1.})
    {
        synth1x::dsp::Filter filter;filter.prepare({static_cast<float>(rate),64,1});
        filter.configure(mode,resonance);
        for(int frame=0;frame<12000;++frame)
        {
            const double index=(frame%2048)*(1023./2047.);
            const double output=filter.process(frame%97==0 ? .5 : 0.,index);
            ASSERT_TRUE(std::isfinite(output)) << rate << " " << mode << " " << resonance;
            ASSERT_LT(std::abs(output),10.) << rate << " " << mode << " " << resonance;
            if(frame%64==63)filter.finishNativeBlock();
        }
        filter.reset();
        for(int frame=0;frame<64;++frame)EXPECT_EQ(filter.process(0,0),0);
    }
}

TEST(FilterPath, CoefficientPreparationPreservesAnalyticPrecisionBeforeFloatStorage)
{
    for(int rate:{8000,44100,48000,96000})for(float index:{0.f,63.5f,333.25f,511.f,900.f,1023.f})
    {
        SCOPED_TRACE(::testing::Message()<<"rate="<<rate<<" index="<<index);
        const float frequency=static_cast<float>(15.L*std::exp(std::log(1066.6666666666667L)*(index/1024.L)));
        const float f=std::min(frequency*2.f/rate,1.f);
        const float limit=std::nextafter(1.f,0.f);
        const float expectedPole=std::clamp(static_cast<float>(3.6L*f-1.6L*f*f-1.L),-limit,limit);
        const float square=(f*2.5f)*f;
        const float expectedFeedback=static_cast<float>(std::exp(1.386249L*(1.L-(4.3L*f-square)/2.L)));
        synth1x::dsp::Lp24Kernel lp;
        lp.prepare(rate);lp.configure(index,1.f);
        EXPECT_EQ(lp.getA(),expectedPole);
        EXPECT_EQ(lp.getFeedback(),expectedFeedback);
        if(index<=511)
        {
            synth1x::dsp::StateVariableFilter svf;
            for(float resonance:{0.f,.125f,.7f,1.f})
            {
                svf.configure(static_cast<float>(rate),index,resonance);
                const float expectedStep=static_cast<float>(2.L*std::sin(static_cast<long double>(frequency)*3.1415926535897932384626433832795L/(rate*2.L)));
                EXPECT_EQ(svf.getCoefficient(),expectedStep);
                EXPECT_EQ(svf.getGain(),static_cast<float>(1.L-.7L*resonance));
            }
        }
    }
}

TEST(FilterPath, DiodeRetainsSubFloatImpulseResponseState)
{
    synth1x::dsp::DiodeKernel diode;
    diode.configure(44100,128,.5f);
    // A normal Float32 input produces smaller internal ladder stages.
    diode.process(std::numeric_limits<float>::min());
    bool retained=false;
    for(auto value:diode.readState())
    {
        EXPECT_TRUE(std::isfinite(value));
        retained|=std::abs(value)>0 && std::abs(value)<static_cast<double>(std::numeric_limits<float>::denorm_min());
    }
    EXPECT_TRUE(retained);
}

TEST(FilterPath, ResonanceCacheMatchesForcedFrequencyPreparation)
{
    for(int rate:{8000,44100,48000,48001,96000})for(float index:{0.f,128.25f,1023.f})
    {
        synth1x::dsp::Lp24Kernel lp;lp.prepare(rate);
        synth1x::dsp::StateVariableFilter sv;
        synth1x::dsp::DiodeKernel diode;
        for(float resonance:{0.f,.5f,.91f,1.f,.1f,1.f,.9f})
        {
            SCOPED_TRACE(::testing::Message()<<rate<<" / "<<index<<" / "<<resonance);
            auto lpReference=lp;auto svReference=sv;auto diodeReference=diode;
            const float other=index>0 ? index-.5f : index+.5f;
            lpReference.prepare(rate,true);
            svReference.configure(static_cast<float>(rate),other,resonance);
            diodeReference.configure(rate,other,resonance);
            lp.configure(index,resonance);lpReference.configure(index,resonance);
            sv.configure(static_cast<float>(rate),index,resonance);svReference.configure(static_cast<float>(rate),index,resonance);
            diode.configure(rate,index,resonance);diodeReference.configure(rate,index,resonance);
            for(int i=0;i<64;++i)
            {
                const float input=std::sin(i*.13f)*.1f;
                EXPECT_EQ(lp.process(input),lpReference.process(input));
                EXPECT_EQ(sv.process(input),svReference.process(input));
                EXPECT_EQ(diode.process(input),diodeReference.process(input));
            }
            EXPECT_EQ(diode.readState(),diodeReference.readState());
        }
    }
}

#if SYNTH1X_DIODE_PAIR
TEST(FilterPath, PairedDiodeKeepsScalarBitsAcrossIndependentCutoffSpans)
{
    using synth1x::dsp::DiodeKernel;
    for (const int rate : {44100, 48000, 48001, 96000})
    {
        std::array<DiodeKernel,2> scalar, paired;
        std::array<float,17> first, second;
        for (int span=0;span<384;++span)
        {
            const double firstIndex=span<192 ? 1023.0 : 700.25;
            const double secondIndex=span%7==0 ? 999.75 : 1023.0;
            for (auto* kernels : {&scalar,&paired})
            {
                (*kernels)[0].configure(rate,firstIndex,1.0f);
                (*kernels)[1].configure(rate,secondIndex,span<128 ? 1.0f : 0.8f);
            }
            for (std::size_t frame=0;frame<first.size();++frame)
            {
                const float signal=static_cast<float>(static_cast<int>((span+frame*13)%29)-14);
                first[frame]=frame==0 ? -0.0f : signal*0.025f;
                second[frame]=frame==0 ? 0.0f : signal*2.0f;
            }
            paired[0].processPair(paired[1],first.data(),second.data(),static_cast<int>(first.size()),
                [&](int frame,float left,float right) {
                    EXPECT_EQ(std::bit_cast<uint32_t>(left),std::bit_cast<uint32_t>(scalar[0].process(first[frame])));
                    EXPECT_EQ(std::bit_cast<uint32_t>(right),std::bit_cast<uint32_t>(scalar[1].process(second[frame])));
                });
            for (std::size_t lane=0;lane<paired.size();++lane)
                for (std::size_t stage=0;stage<paired[lane].readState().size();++stage)
                    EXPECT_EQ(std::bit_cast<uint64_t>(paired[lane].readState()[stage]),
                              std::bit_cast<uint64_t>(scalar[lane].readState()[stage]));
        }
    }
}
#endif

#if SYNTH1X_STEREO_SIMD
TEST(FilterPath, PairedLp24ClipsOnlyLanesAboveTheResonanceThreshold)
{
    // The first sample exceeds the clip level in both lanes before limiting.
    const float left[]{1024.f,0.f},right[]{-1024.f,0.f};
    for(bool clipLeft:{false,true})for(bool clipRight:{false,true})
    {
        synth1x::dsp::Lp24Kernel a,b;
        a.prepare(96000);b.prepare(96000);
        a.configure(1023.f,clipLeft ? .91f : .9f);
        b.configure(1023.f,clipRight ? .91f : .9f);
        std::array<float,2> first{};
        a.processPair(b,left,right,2,[&](int frame,float l,float r) {
            if(frame==0)first={l,r};
        });
        if(clipLeft)EXPECT_EQ(first[0],20.f);
        else EXPECT_GT(first[0],20.f);
        if(clipRight)EXPECT_EQ(first[1],-20.f);
        else EXPECT_LT(first[1],-20.f);
    }
}

TEST(FilterPath, PairedLp24PreservesIndependentResonanceAndSmoothing)
{
    using synth1x::dsp::Lp24Kernel;
    for(int rate:{44100,96000})
    {
        std::array<Lp24Kernel,2> scalar,paired;
        for(auto* kernels:{&scalar,&paired})
            for(auto& kernel:*kernels)kernel.prepare(rate);
        std::array<float,31> left,right;
        for(int span=0;span<128;++span)
        {
            for(auto* kernels:{&scalar,&paired})
            {
                (*kernels)[0].configure(span%3==0 ? 1023.0f : 702.25f,1.0f);
                (*kernels)[1].configure(span%5==0 ? 511.5f : 902.0f,span%11==0 ? 0.98f : 0.2f);
            }
            for(int i=0;i<static_cast<int>(left.size());++i)
            {
                left[i]=i ? static_cast<float>((span+i*13)%31-15)*.7f : -0.0f;
                right[i]=i ? static_cast<float>((span+i*3)%31-15)*.02f : 0.0f;
            }
            paired[0].processPair(paired[1],left.data(),right.data(),static_cast<int>(left.size()),
                [&](int i,float a,float b) {
                    EXPECT_EQ(std::bit_cast<uint32_t>(a),std::bit_cast<uint32_t>(scalar[0].process(left[i])));
                    EXPECT_EQ(std::bit_cast<uint32_t>(b),std::bit_cast<uint32_t>(scalar[1].process(right[i])));
                });
            for(int channel=0;channel<2;++channel)
            {
                std::array<float,14> expected,actual;
                scalar[channel].copyState(expected.data());
                paired[channel].copyState(actual.data());
                for(std::size_t i=0;i<expected.size();++i)
                    EXPECT_EQ(std::bit_cast<uint32_t>(expected[i]),std::bit_cast<uint32_t>(actual[i]));
            }
        }
    }
}

TEST(FilterPath, PairedSvfKeepsScalarBitsAcrossModesAndResonance)
{
    using synth1x::dsp::StateVariableFilter;
    const auto bits=[](float sample){return std::bit_cast<uint32_t>(sample);};
    for(float rate:{44100.0f,48000.0f,96000.0f})
        for(int mode:{0,2,3})
        {
            std::array<StateVariableFilter,2> scalar,paired;
            std::array<float,17> left,right;
            for(int span=0;span<64;++span)
            {
                for(auto* kernels:{&scalar,&paired})
                {
                    (*kernels)[0].configure(rate,span%3==0 ? 1023.0f : 500.25f,span%2==0 ? 1.0f : 0.5f);
                    (*kernels)[1].configure(rate,span%5==0 ? 900.5f : 750.0f,span%2==0 ? 0.2f : 0.98f);
                }
                for(int frame=0;frame<static_cast<int>(left.size());++frame)
                {
                    left[frame]=frame ? static_cast<float>((span+frame*13)%31-15)*3.0f : -0.0f;
                    right[frame]=frame ? static_cast<float>((span+frame*3)%31-15)*4.0f : 0.0f;
                }
                paired[0].processPair(paired[1],left.data(),right.data(),static_cast<int>(left.size()),mode,
                    [&](int frame,float first,float second) {
                        EXPECT_EQ(bits(first),bits(scalar[0].process(left[frame],mode)));
                        EXPECT_EQ(bits(second),bits(scalar[1].process(right[frame],mode)));
                    });
                for(std::size_t lane=0;lane<paired.size();++lane)
                {
                    EXPECT_EQ(bits(paired[lane].getLow()),bits(scalar[lane].getLow()));
                    EXPECT_EQ(bits(paired[lane].getBand()),bits(scalar[lane].getBand()));
                }
            }
        }
}
#endif

TEST(FilterPath, ProjectedCutoffSeparatesHeldJumpsAndPreservesNativeDispatch)
{
    using namespace synth1x::dsp;
    FilterEnvelope envelope;
    CutoffControl cutoff;
    cutoff.prepare(48000);
    VoiceControlBuffer indices{},starts{};
    const float values[]{0,0,0,0,0,0};
    const int remaining[]{6,5,4,3,2,1};
    ReceiverLfoView lfos;
    lfos.available=true;
    lfos.receivers[0]={true,synth1x::LfoDestination::Filter};
    lfos.values[0]=values;
    lfos.remaining[0]=remaining;
    // With base index 512 the positive LFO range has half the dial's scale.
    // Follow each projected endpoint, then start on the high side of the reset.
    const float points[]{0,2, 2,4, 4,8, 8,16, 400,400, 400,400};
    auto render=[&] {
        FilterControlRenderer::renderProjected({true,true,512},lfos,envelope,cutoff,0,0,6,indices,starts,points);
    };
    render();
    for(int i=0;i<4;++i)
    {
        EXPECT_EQ(starts[i],512+points[2*i]*.5f);
        EXPECT_EQ(indices[i],512+points[2*i+1]*.5f);
    }
    EXPECT_EQ(starts[4],712.f);
    EXPECT_EQ(indices[5],712.f);
    EXPECT_EQ(cutoff.getCurrent(),512.f);
    EXPECT_EQ(cutoff.getElapsed(),2406);

    // Even a same-value live edit starts the receiver clock.
    cutoff.restart();
    render();
    EXPECT_EQ(cutoff.getElapsed(),6);
    for(int i=0;i<6;++i)
    {
        EXPECT_EQ(indices[i],512.f);
        EXPECT_LT(starts[i],0.f);
    }
}

TEST(FilterPath, OversampledSvfInterpolatesCoefficientsAndResetsItsFirstTarget)
{
    using namespace synth1x::dsp;
    Filter filter;
    filter.prepare({192000,64,2});
    filter.configure(0,.5f);
    StateVariableFilter start,end,reference;
    start.configure(192000,400,.5f);
    end.configure(192000,960,.5f);
    std::array<float,4> zeros{};
    filter.renderOversampled(zeros.data(),4,{400});
    std::array<float,4> signal{.1f,.04f,-.01f,.02f};
    const auto input=signal;
    filter.renderOversampled(signal.data(),4,{960});
    for(int i=0;i<4;++i)
    {
        const float mix=(i+1)*.25f;
        reference.configureCoefficients((1-mix)*start.getCoefficient()+mix*end.getCoefficient(),.5f);
        EXPECT_NEAR(signal[i],reference.process(input[i]),1e-7f);
    }
    filter.reset();
    signal=input;
    filter.renderOversampled(signal.data(),4,{400});
    for(int i=0;i<4;++i)EXPECT_EQ(signal[i],start.process(input[i]));
}

#if SYNTH1X_DIODE_PAIR
TEST(FilterPath, OversampledPairsFollowIndependentScalarRampsAndJumps)
{
    using synth1x::dsp::Filter;
    for(int factor:{2,4,8,16})for(int mode=0;mode<5;++mode)
    {
        if(!Filter::supportsPairedMode(mode))continue;
        SCOPED_TRACE(factor);
        SCOPED_TRACE(mode);
        Filter left,right;
        for(auto* f:{&left,&right})
        {
            f->prepare({48000.f*factor,64,2});
            f->configure(mode,f==&left ? .95f : .35f,.25f);
        }
        auto a=left,b=right;
        for(int frame=0;frame<96;++frame)
        {
            std::array<float,16> x{},y{};
            for(int j=0;j<factor;++j)
            {
                x[j]=((frame*7+j)%11-5)*.25f;
                y[j]=((frame*3+j)%19-9)*.125f;
            }
            auto u=x,v=y;
            const Filter::Cutoff first{320.25f+(frame/3%5)*128};
            const Filter::Cutoff second{950.f-(frame%7)*63,frame%7==0 ? 960.f : -1.f};
            left.renderOversampledPair(right,x.data(),y.data(),factor,first,second);
            a.renderOversampled(u.data(),factor,first);
            b.renderOversampled(v.data(),factor,second);
            ASSERT_EQ(x,u);
            ASSERT_EQ(y,v);
        }
    }
}
#endif
