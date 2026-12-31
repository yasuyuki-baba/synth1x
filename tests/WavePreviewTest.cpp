#include <gtest/gtest.h>
#include "editor/WavePreview.h"
#include <array>
#include <initializer_list>
#include <numbers>
#include <utility>

using synth1x::editor::wavePreview;

TEST(WavePreview, OscillatorsUseSourceSelectorsAndTheirFallbacks)
{
    EXPECT_FLOAT_EQ(wavePreview(0,0,.25f),1.f);
    EXPECT_FLOAT_EQ(wavePreview(0,1,.25f),.5f);
    EXPECT_FLOAT_EQ(wavePreview(0,3,.125f),.5f);
    EXPECT_FLOAT_EQ(wavePreview(1,3,1.75f),-1.f);
    EXPECT_FLOAT_EQ(wavePreview(96,1,.75f),-1.f);
    EXPECT_FLOAT_EQ(wavePreview(96,2,.25f),.5f);
    EXPECT_EQ(wavePreview(1,0,.25f),wavePreview(1,1,.25f));
    EXPECT_EQ(wavePreview(0,127,.25f),wavePreview(0,0,.25f));
    EXPECT_EQ(wavePreview(96,127,.25f),wavePreview(96,0,.25f));
    const float noise=wavePreview(1,4,.25f);
    EXPECT_NE(wavePreview(1,4,.5f),noise);
    EXPECT_EQ(wavePreview(1,4,.25f),noise);
}

TEST(WavePreview, PulseWidthAffectsBothOscillatorsButNotSub)
{
    for(int osc:{0,1})
    {
        EXPECT_EQ(wavePreview(osc,2,.749f,63.5f),1.f);
        EXPECT_EQ(wavePreview(osc,2,.751f,63.5f),-1.f);
        EXPECT_EQ(wavePreview(osc,2,.6f,127.f),-1.f);
        EXPECT_EQ(wavePreview(osc,2,.997f,0.f),-1.f);
    }
    EXPECT_EQ(wavePreview(96,3,.499f,127.f),1.f);
    EXPECT_EQ(wavePreview(96,3,.501f,0.f),-1.f);
}

TEST(WavePreview, BothLfosUseTheSameShapesAndRepeatableRandomTargets)
{
    for(int lfo:{42,47})
    {
        EXPECT_EQ(wavePreview(lfo,0,.25f),.5f);
        EXPECT_EQ(wavePreview(lfo,1,0),-1.f);
        EXPECT_EQ(wavePreview(lfo,1,.5f),1.f);
        EXPECT_EQ(wavePreview(lfo,2,.5f),-1.f);
        EXPECT_FLOAT_EQ(wavePreview(lfo,5,.25f),1.f);
        EXPECT_EQ(wavePreview(lfo,127,.25f),wavePreview(lfo,5,.25f));
        const float first=wavePreview(lfo,3,0),second=wavePreview(lfo,3,1);
        EXPECT_NE(first,second);
        EXPECT_EQ(wavePreview(lfo,3,.99f),first);
        EXPECT_EQ(wavePreview(lfo,4,0),first);
        EXPECT_FLOAT_EQ(wavePreview(lfo,4,.5f),.5f*(first+second));
        EXPECT_EQ(wavePreview(lfo,4,1),second);
    }
}

namespace
{
using synth1x::editor::OscillatorPreview;

// Set source parameters by ID so the checks also cover the preview's bindings.
OscillatorPreview combined(std::initializer_list<std::pair<int,float>> edits={})
{
    std::array<float,128> dials{};
    dials[1]=dials[4]=dials[91]=1; // Saw slave, keyboard tracking, fixed phase.
    dials[2]=dials[3]=dials[8]=dials[72]=64;
    for(auto [index,value]:edits) dials[index]=value;
    OscillatorPreview::Values values{};
    for(size_t i=0;i<values.size();++i) values[i]=dials[OscillatorPreview::parameters[i]];
    return OscillatorPreview(values);
}
}

TEST(WavePreview, MixCrossfadesWhileRingMultipliesAndSuppressesFmPhase)
{
    const auto first=combined(),second=combined({{5,127}});
    const auto half=combined({{5,63.5f}}),ring=combined({{5,127},{7,1}});
    EXPECT_GT(first.peak,.99f);
    EXPECT_GT(second.peak,.9f);
    for(int i=0;i<=first.steps;++i)
    {
        EXPECT_NEAR(half.samples[i],.5f*(first.samples[i]+second.samples[i]),1.e-6f);
        EXPECT_NEAR(ring.samples[i],first.samples[i]*second.samples[i],1.e-6f);
    }
    EXPECT_NE(combined({{45,74.5f}}).samples,first.samples);
    EXPECT_EQ(combined({{5,127},{7,1},{45,74.5f}}).samples,ring.samples);
    // Ring keeps the special OSC2 pulse gain when FM is active.
    const auto pulse=combined({{1,2},{5,127},{7,1}});
    const auto boosted=combined({{1,2},{5,127},{7,1},{45,80}});
    EXPECT_NEAR(boosted.peak,2.f*pulse.peak,1.e-6f);
    EXPECT_NE(pulse.samples,combined({{1,2},{5,127},{7,1},{8,105}}).samples);
}

TEST(WavePreview, SourcesStayHighlightedWhenUsedForModulation)
{
    EXPECT_EQ(combined().sourceActive,(std::array{true,false,false}));
    EXPECT_EQ(combined({{95,20}}).sourceActive,(std::array{true,false,true}));
    EXPECT_EQ(combined({{5,127},{95,20}}).sourceActive,(std::array{false,true,false}));
    EXPECT_EQ(combined({{45,40}}).sourceActive,(std::array{true,true,false}));
    EXPECT_EQ(combined({{5,127},{6,1}}).sourceActive,(std::array{true,true,false}));
    EXPECT_EQ(combined({{5,127},{7,1}}).sourceActive,(std::array{true,true,false}));
    EXPECT_EQ(combined({{5,64},{95,20}}).sourceActive,(std::array{true,true,true}));
}

TEST(WavePreview, SyncResetsTheDetunedSlaveOnlyAfterTheFirstMasterCycle)
{
    const auto free=combined({{5,127},{2,72}}),sync=combined({{5,127},{2,72},{6,1}});
    // MIDI 60 at 48 kHz wraps between frames 183 and 184.
    for(int i=0;i<184;++i) EXPECT_EQ(free.samples[i],sync.samples[i]);
    EXPECT_NE(free.samples[184],sync.samples[184]);
    EXPECT_TRUE(sync.showDirect);
    EXPECT_EQ(sync.direct,free.samples);
    EXPECT_EQ(sync.directPeak,free.peak);
    for(int i=0;i<=sync.steps;++i)
    {
        EXPECT_FALSE(free.resets[i]);
        EXPECT_EQ(sync.resets[i],i==184 || i==367);
    }
    const auto fixed=combined({{5,127},{2,72},{4,0}});
    EXPECT_NE(free.samples,fixed.samples);
    EXPECT_EQ(fixed.samples,combined({{5,127},{2,72},{4,0},{9,12}}).samples);
    EXPECT_NE(free.samples,combined({{5,127},{2,72},{9,12}}).samples);
    EXPECT_NE(free.samples,combined({{5,127},{2,72},{3,74.5f}}).samples);
    EXPECT_NE(free.samples,combined({{5,127},{2,72},{91,127}}).samples);
}

TEST(WavePreview, DirectComparisonKeepsTheSameVoicingAndHidesIdenticalTraces)
{
    const auto plain=combined({{0,2},{8,39},{5,57.5f},{76,71},{95,42},{97,1},{91,103}});
    const auto fm=combined({{0,2},{8,39},{5,57.5f},{76,71},{95,42},{97,1},{91,103},{45,74}});
    EXPECT_FALSE(plain.showDirect);
    EXPECT_TRUE(fm.fmActive);
    EXPECT_TRUE(fm.showDirect);
    EXPECT_FLOAT_EQ(fm.balance,57.5f/127.f);
    EXPECT_EQ(fm.direct,plain.samples);
    EXPECT_NE(fm.samples,fm.direct);
    // With OSC2 muted, Sync still resets the slave but cannot affect the mix.
    const auto muted=combined({{6,1}});
    EXPECT_TRUE(muted.syncActive);
    EXPECT_EQ(muted.samples,muted.direct);
    EXPECT_FALSE(muted.showDirect);
}

TEST(WavePreview, NoiseResetsFollowTheNativeFmClockAndRingTakesPriority)
{
    // At this fractional depth (1125475.25), negative noise cancels the
    // native increment exactly. The audible phase carries -0.25 per frame.
    const auto fm=combined({{1,4},{5,127},{6,1},{45,52.884258f}});
    const auto ring=combined({{1,4},{5,127},{6,1},{45,52.884258f},{7,1}});
    const auto noise=combined({{1,4},{5,127}});
    EXPECT_EQ(fm.direct,noise.samples);
    EXPECT_EQ(ring.direct,noise.samples);
    EXPECT_TRUE(ring.ringActive);
    EXPECT_FALSE(ring.fmActive);
    for(int i=0;i<=fm.steps;++i)
    {
        EXPECT_EQ(fm.resets[i],i==217 || i==434);
        EXPECT_EQ(ring.resets[i],i==184 || i==367);
    }
}

TEST(WavePreview, SubTracksTheFirstOscillatorAndFadesOutWithIt)
{
    const auto first=combined(),down=combined({{95,31.75f},{97,1}});
    for(int i=0;i<=first.steps;++i)
    {
        const double phase=2.*std::numbers::pi*261.625565*i/48000.;
        EXPECT_NEAR(first.samples[i],std::sin(phase),.0001);
        // Level 31.75 gives unity gain before normalization.
        EXPECT_NEAR(down.samples[i],.5*(std::sin(phase)+std::sin(.5*phase)),.0001);
    }
    EXPECT_EQ(combined({{5,127},{95,127},{96,3}}).samples,combined({{5,127}}).samples);
}

TEST(WavePreview, NoiseAndStackStartFreshOnEveryRedraw)
{
    const auto render=[] { return combined({{1,4},{5,49},{45,60},{76,84},{91,0}}); };
    const auto example=render();
    EXPECT_NE(example.samples,combined({{1,4},{5,49},{45,60},{91,0}}).samples);
    EXPECT_EQ(example.samples,render().samples);
    float peak=0;
    for(float sample:example.samples)
    {
        ASSERT_TRUE(std::isfinite(sample));
        peak=std::max(peak,std::abs(sample));
    }
    EXPECT_EQ(peak,example.peak);
}
