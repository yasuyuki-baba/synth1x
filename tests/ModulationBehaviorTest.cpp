#include <gtest/gtest.h>
#include "dsp/SharedModulationRuntime.h"
#include "dsp/FractionalDial.h"
#include "dsp/ModulationEnvelope.h"
#include "dsp/LfoShape.h"
#include "dsp/AmplitudeBlockRenderer.h"
#include "dsp/OscillatorAudioRenderer.h"
#include "dsp/OscillatorControlRenderer.h"
#include "dsp/FilterControlRenderer.h"
#include "render/VoiceConfiguration.h"
#include "render/LfoViews.h"
#include "render/PanConfiguration.h"
#include "SynthEngine.h"
#include "../tools/host_scenarios.h"
#include <cmath>
#include <bit>
#include <cstring>
#include <numbers>
#include <type_traits>
#include <utility>
#include <vector>
namespace
{
synth1x::dsp::SharedModulationSettings sharedSettings()
{
    synth1x::dsp::SharedModulationSettings settings;
    for(auto& lfo:settings.lfos)
    { lfo.on=true;  lfo.keySync=true; lfo.amount=.5f; lfo.speed=.5f; }
    return settings;
}
void prepare(synth1x::dsp::SharedModulationRuntime& runtime,const synth1x::dsp::SharedModulationSettings& settings)
{ runtime.prepareBlock(64); runtime.synchronize(settings,48000); }
void advance(synth1x::dsp::SharedModulationRuntime& runtime,const synth1x::dsp::SharedModulationSettings& settings)
{ runtime.beginChunk(0); runtime.renderSpan(0,64,settings); }
}

TEST(ModulationBehavior, FilterAndPulseFollowTheSharedClockAcrossSawResets)
{
    using namespace synth1x::dsp;
    for(int wave:{0,1,2})
    {
        SCOPED_TRACE(wave);
        auto settings=sharedSettings();
        settings.filterReceiver=true;
        auto& lfo=settings.lfos[0];
        lfo.dest=synth1x::LfoDestination::Filter;
        lfo.amount=lfo.speed=1.f;
        lfo.wave=wave;
        settings.pulseWidthReceiver=true;
        settings.lfos[1]=lfo;
        settings.lfos[1].dest=synth1x::LfoDestination::PulseWidth;
        SharedModulationRuntime runtime;
        prepare(runtime,settings);
        for(int i=0;i<128;++i)advance(runtime,settings);
        const auto& clock=runtime.clock(0);
        ASSERT_EQ(clock.currentHz,clock.targetHz);
        runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
        runtime.setOversamplingFactor(8);
        // Begin the test span three frames before a cycle boundary.
        const int period=clock.period;
        for(int left=period-3;left>0;left-=64)runtime.renderSpan(0,std::min(left,64),settings);
        runtime.beginChunk(120);
        runtime.renderSpan(123,9,settings);
        const auto& block=runtime.block();
        ASSERT_TRUE(block.filterProjectionActive);
        const auto view=synth1x::render::receiverLfos(&block,123,settings.lfos[0],settings.lfos[1]);
        ASSERT_NE(view.pulseEndpoints,nullptr);
        EXPECT_EQ(view.pulseWidths,nullptr);
        for(int i=0;i<9;++i)
        {
            const int counter=(period-3+i)%period;
            const double tick=counter+7./8;
            const double cycle=tick/period;
            const double expected=wave==0 ? 0.5*(1+std::sin(2*std::numbers::pi*cycle))
                : wave==1 ? (tick<period/2 ? tick/(period/2) : (period-tick)/(period-period/2))
                : 1-cycle;
            const int offset=2*(3+i);
            const float start=block.filterEndpoints[offset],end=block.filterEndpoints[offset+1];
            EXPECT_NEAR(end,1024*expected,.001);
            EXPECT_NEAR(view.pulseEndpoints[2*i+1],128*(2*expected-1),.0003);
            if(wave==2 && counter==0)
                EXPECT_NEAR((7*view.pulseEndpoints[2*i]+view.pulseEndpoints[2*i+1])/8,128,.0001);
            if(wave==2 && counter==0)EXPECT_NEAR(start+(end-start)/8,1024,.0002);
            else if(i>0)EXPECT_EQ(start,block.filterEndpoints[offset-1]);
        }
    }
}

TEST(ModulationBehavior, PitchUsesFrameMidpointsAcrossSawResetsAndKeepsTheNativeQueries)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.pitchReceiver=true;
    auto& both=settings.lfos[0];
    auto& second=settings.lfos[1];
    both.dest=synth1x::LfoDestination::BothOscillators;
    both.amount=both.speed=second.speed=1.f;
    second.dest=synth1x::LfoDestination::Oscillator2;
    second.wave=2;
    second.amount=1.5f/127; // Halfway between the one- and two-unit pitch knots.
    SharedModulationRuntime runtime;
    prepare(runtime,settings);
    for(int i=0;i<128;++i)advance(runtime,settings);
    const auto& clock=runtime.clock(0);
    ASSERT_EQ(clock.currentHz,clock.targetHz);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
    const int period=clock.period;
    for(int wave:{0,1})
    for(int factor:{2,4,8,16,1})
    {
        SCOPED_TRACE(wave);
        SCOPED_TRACE(factor);
        both.wave=wave;
        runtime.setOversamplingFactor(factor);
        runtime.beginChunk(0);
        for(int left=period-3-clock.counter;left>0;left-=64)runtime.renderSpan(0,std::min(left,64),settings);
        runtime.beginChunk(120);
        runtime.renderSpan(123,9,settings);
        EXPECT_EQ(clock.counter,6);
        const auto& block=runtime.block();
        const auto view=synth1x::render::receiverLfos(&block,123,both,second);
        for(int i=0;i<9;++i)
        {
            const auto pitch=OscillatorAudioRenderer::pitchAt(view,i);
            EXPECT_EQ(block.controls[0][3+i],block.controls[0][3]);
            EXPECT_EQ(block.controls[1][3+i],block.controls[1][3]);
            if(factor==1)
            {
                EXPECT_EQ(pitch[0],block.controls[0][3]);
                EXPECT_EQ(pitch[1],pitch[0]+block.controls[1][3]);
                continue;
            }
            const double cycle=((period-3+i)%period+0.5)/period;
            const double shape=wave==0 ? std::sin(2*std::numbers::pi*cycle)
                : 1-4*std::abs(cycle-.5);
            EXPECT_NEAR(pitch[0],640*shape,.002);
            EXPECT_NEAR(pitch[1]-pitch[0],1.5*(1-2*cycle),.0001);
        }
    }
}

TEST(ModulationBehavior, SquarePitchSwitchesInsideAHeldSpanWhileOsc2FollowsRandomTargets)
{
    using namespace synth1x::dsp;
    using synth1x::LfoDestination;
    auto settings=sharedSettings();
    settings.pitchReceiver=true;
    settings.lfos[0]={true,3,LfoDestination::BothOscillators,109.f/127,1.f,false,true};
    settings.lfos[1]={true,5,LfoDestination::Oscillator2,1.f,1.f,false,true};
    LfoHistoryEvent load;
    load.kind=LfoHistoryEvent::Kind::Load;
    load.randomAdmitted=true;
    load.randomControls={{{2,2,127},{1,4,127}}};
    SharedModulationRuntime native,projected;
    for(auto* runtime:{&native,&projected})
    {
        runtime->applyHistory(load,120);
        prepare(*runtime,settings);
    }
    projected.setOversamplingFactor(8);
    const auto seed=native.randomState().random.state;
    bool crossedHeldEdge=false;
    for(int span=0;span<64;++span)
    {
        const auto square=native.clock(0),smooth=native.clock(1);
        const auto target=native.randomState().targets[1];
        const int n=native.randomBoundary(64,settings);
        ASSERT_EQ(projected.randomBoundary(64,settings),n);
        for(auto* runtime:{&native,&projected})
        {
            runtime->beginChunk(0);
            runtime->renderSpan(0,n,settings);
        }
        ASSERT_EQ(projected.block().controls,native.block().controls);
        ASSERT_EQ(projected.block().controlRemaining,native.block().controlRemaining);
        ASSERT_EQ(projected.randomState().random.state,native.randomState().random.state);
        for(int slot:{0,1})
        {
            ASSERT_FALSE(native.block().midpointActive[slot]);
            ASSERT_EQ(projected.clock(slot).counter,native.clock(slot).counter);
        }
        const auto view=synth1x::render::receiverLfos(&projected.block(),0,settings.lfos[0],settings.lfos[1]);
        for(int i=0;i<n;++i)
        {
            const int tick=(square.counter+i)%square.period;
            const double shared=tick<square.period/2 ? 640. : -640.;
            const double phase=(smooth.counter+i+.5)/smooth.period;
            const double second=target.previous+(target.current-target.previous)*phase;
            const auto pitch=OscillatorAudioRenderer::pitchAt(view,i);
            ASSERT_EQ(pitch[0],shared);
            ASSERT_NEAR(pitch[1],shared+second,.0002);
            crossedHeldEdge|=native.block().controls[0][i]!=shared;
        }
    }
    EXPECT_TRUE(crossedHeldEdge);
    EXPECT_NE(native.randomState().random.state,seed);
}

TEST(ModulationBehavior, PitchFollowsTheCurrentWaveAndClearsProjectionAtZeroDepth)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.pitchReceiver=true;
    settings.lfos[0].on=false;
    auto& lfo=settings.lfos[1];
    lfo.amount=64.f/127;
    SharedModulationRuntime runtime;
    prepare(runtime,settings);
    runtime.applyHistory({LfoHistoryEvent::Kind::RandomEdit,49,64},120);
    runtime.setOversamplingFactor(8);
    for(int wave:{3,4,5,0})
    {
        SCOPED_TRACE(wave);
        lfo.wave=1;
        advance(runtime,settings);
        lfo.wave=wave;
        if(wave==0)lfo.amount=0.f;
        else runtime.applyHistory({LfoHistoryEvent::Kind::RandomEdit,47,wave-1},120);
        const auto random=runtime.randomState().random.state;
        const auto target=runtime.randomState().targets[1];
        const auto clock=runtime.clock(1);
        advance(runtime,settings);
        EXPECT_EQ(runtime.randomState().random.state,random);
        const auto& block=runtime.block();
        EXPECT_EQ(block.midpointActive[1],wave!=0);
        const auto view=synth1x::render::receiverLfos(&block,0,settings.lfos[0],lfo);
        for(int i=0;i<64;++i)
        {
            const double cycle=(clock.counter+i+.5)/clock.period;
            const double expected=wave==5
                ? target.previous+(target.current-target.previous)*cycle : block.controls[1][i];
            EXPECT_NEAR(OscillatorAudioRenderer::pitchAt(view,i)[1],expected,.0001);
        }
    }
}

TEST(ModulationBehavior, SharedPulseWidthsMatchPerVoiceMappingAndRespectHeldSteps)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.pulseWidthReceiver=true;
    settings.sharedPulseWidth=1.f;
    for(auto& lfo:settings.lfos)
    {
        lfo.dest=synth1x::LfoDestination::PulseWidth;
        lfo.amount=16.f/127;
    }
    settings.lfos[0].wave=3;
    settings.lfos[1].wave=1;
    SharedModulationRuntime runtime;
    prepare(runtime,settings);
    for(int factor:{2,4,8,16,1})
    {
        runtime.setOversamplingFactor(factor);
        runtime.beginChunk(400);
        runtime.renderSpan(405,18,settings);
        const auto& block=runtime.block();
        const auto view=synth1x::render::receiverLfos(&block,405,settings.lfos[0],settings.lfos[1]);
        if(factor==1)
        {
            EXPECT_EQ(view.pulseEndpoints,nullptr);
            EXPECT_EQ(view.pulseWidths,nullptr);
            continue;
        }
        ASSERT_NE(view.pulseEndpoints,nullptr);
        ASSERT_NE(view.pulseWidths,nullptr);
        for(int i=0;i<18;++i)
        {
            // With a width dial of 127, each modulation unit maps to eight bins.
            EXPECT_GE(view.pulseEndpoints[2*i+1],view.values[0][i]-16.f);
            EXPECT_LE(view.pulseEndpoints[2*i+1],view.values[0][i]+16.f);
            for(int step=0;step<factor;++step)
            {
                const auto width=view.pulseWidths[i*factor+step];
                const float u=float(step+1)/factor;
                const float value=(1-u)*view.pulseEndpoints[2*i]+u*view.pulseEndpoints[2*i+1];
                EXPECT_NEAR(width.low+width.fraction,1024.f+8.f*value,.0003f);
            }
        }
    }
    runtime.setOversamplingFactor(8);
    advance(runtime,settings);
    ASSERT_TRUE(runtime.block().pulseProjectionActive);
    settings.lfos[1].amount=0.f;
    advance(runtime,settings);
    EXPECT_FALSE(runtime.block().pulseProjectionActive);
    EXPECT_EQ(runtime.block().sharedPulseFactor,0);
}

TEST(ModulationBehavior, SharedPulseWidthFollowsBothSidesOfControlKnots)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.pulseWidthReceiver=true;
    settings.lfos[1].on=false;
    auto& lfo=settings.lfos[0];
    lfo.dest=synth1x::LfoDestination::PulseWidth;
    lfo.wave=1;
    lfo.speed=1.f;
    lfo.amount=1.f;
    for(float dial:{0.f,39.f,65.25f,127.f})
    {
        settings.sharedPulseWidth=dial/127.f;
        SharedModulationRuntime runtime;
        prepare(runtime,settings);
        runtime.setOversamplingFactor(8);
        for(int chunk=0;chunk<8;++chunk)
        {
            advance(runtime,settings);
            const auto& block=runtime.block();
            ASSERT_EQ(block.sharedPulseFactor,8);
            for(int i=0;i<64;++i)
            {
                const auto width=block.pulseWidths[8*i+7];
                const float expected=ModulationEnvelope::pulseWidthForDial(
                    fractionalDial(settings.sharedPulseWidth),block.pulseEndpoints[2*i+1]);
                EXPECT_FLOAT_EQ(width.low+width.fraction,expected);
            }
        }
    }
}

TEST(ModulationBehavior, FilterAndPulseFollowBothClocksAndKeepNativeRandomHistory)
{
    using namespace synth1x::dsp;
    using synth1x::LfoDestination;
    constexpr int factor=4;
    for(auto dest:{LfoDestination::Filter,LfoDestination::PulseWidth})
    for(auto [first,second]:{std::pair{3,3},std::pair{4,4},std::pair{5,5},std::pair{3,5},std::pair{5,4}})
    {
        SCOPED_TRACE(static_cast<int>(dest));
        SCOPED_TRACE(first);
        SCOPED_TRACE(second);
        const bool filter=dest==LfoDestination::Filter;
        auto settings=sharedSettings();
        settings.filterReceiver=filter;
        settings.pulseWidthReceiver=!filter;
        settings.sharedPulseWidth=.5f;
        settings.lfos[0]={true,first,dest,1.f,1.f,false,true};
        settings.lfos[1]={true,second,dest,109.f/127,1.f,false,true};
        LfoHistoryEvent load;
        load.kind=LfoHistoryEvent::Kind::Load;
        load.randomAdmitted=true;
        const int route=filter ? 3 : 5;
        load.randomControls={{{route,first-1,127},{route,second-1,127}}};
        SharedModulationRuntime base,projected;
        for(auto* runtime:{&base,&projected})
        {
            runtime->applyHistory(load,120);
            prepare(*runtime,settings);
        }
        projected.setOversamplingFactor(factor);
        for(int i=0;i<128;++i)
        {
            base.beginChunk(0);
            projected.beginChunk(0);
            for(int offset=0;offset<64;)
            {
                const int n=base.randomBoundary(64-offset,settings);
                ASSERT_EQ(n,projected.randomBoundary(64-offset,settings));
                ASSERT_GT(n,0);
                const LfoClock clocks[]{base.clock(0),base.clock(1)};
                const auto targets=base.randomState().targets;
                base.renderSpan(offset,n,settings);
                projected.renderSpan(offset,n,settings);
                const auto& block=projected.block();
                ASSERT_FALSE(base.block().filterProjectionActive || base.block().pulseProjectionActive);
                ASSERT_EQ(block.filterProjectionActive,filter);
                ASSERT_EQ(block.sharedPulseFactor,block.pulseProjectionActive ? factor : 0);
                if(first==4 && second==4)ASSERT_FALSE(block.pulseProjectionActive);
                ASSERT_EQ(block.controls,base.block().controls);
                ASSERT_EQ(block.controlRemaining,base.block().controlRemaining);
                ASSERT_EQ(projected.randomState().random.state,base.randomState().random.state);

                // Evaluate each slot at the internal sample time before its next draw.
                const auto value=[&](int slot,int frame,double fraction) {
                    const int wave=settings.lfos[slot].wave;
                    const int period=clocks[slot].period;
                    const int tick=(clocks[slot].counter+frame)%period;
                    if(wave==3)return tick<period/2 ? (filter ? 1024. : 128.) : (filter ? 0. : -128.);
                    const auto& target=targets[slot];
                    if(wave==4)return double(target.current);
                    return target.previous+(target.current-target.previous)*((tick+fraction)/period);
                };
                const auto& ends=filter ? block.filterEndpoints : block.pulseEndpoints;
                const bool active=filter || block.pulseProjectionActive;
                for(int frame=0;frame<n;++frame)
                {
                    const int index=offset+frame;
                    const float held=block.controls[0][index]+block.controls[1][index];
                    const double start=active ? ends[2*index] : held;
                    const double end=active ? ends[2*index+1] : held;
                    for(int step=0;step<factor;++step)
                    {
                        const double fraction=double(step)/factor;
                        const double expected=value(0,frame,fraction)+value(1,frame,fraction);
                        ASSERT_NEAR(start+(end-start)*(step+1)/factor,expected,.0004);
                    }
                }
                offset+=n;
            }
        }
    }
}

TEST(ModulationBehavior, FilterProjectionPreservesWrappedSineAndClearsInactiveSpans)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.filterReceiver=true;
    settings.hostBpm=60;
    auto& lfo=settings.lfos[1];
    lfo.dest=synth1x::LfoDestination::Filter;
    lfo.tempoSync=true;
    lfo.speed=0.f;
    settings.pitchReceiver=true;
    settings.lfos[0]=lfo;
    settings.lfos[0].dest=synth1x::LfoDestination::Oscillator2;
    SharedModulationRuntime runtime;
    prepare(runtime,settings);
    runtime.setOversamplingFactor(16);
    advance(runtime,settings);
    ASSERT_GT(runtime.clock(1).period,1<<21);
    advance(runtime,settings);
    const auto& block=runtime.block();
    EXPECT_FALSE(block.midpointActive[0]);
    ASSERT_TRUE(block.filterProjectionActive);
    for(int i=0;i<64;++i)
    {
        EXPECT_EQ(block.filterEndpoints[2*i],block.controls[1][i]);
        EXPECT_EQ(block.filterEndpoints[2*i+1],block.controls[1][i]);
    }
    lfo.amount=0.f;
    advance(runtime,settings);
    EXPECT_FALSE(block.filterProjectionActive);
    lfo.amount=1.f;
    advance(runtime,settings);
    EXPECT_TRUE(block.filterProjectionActive);
    runtime.setOversamplingFactor(1);
    advance(runtime,settings);
    EXPECT_FALSE(block.filterProjectionActive);
}

TEST(ModulationBehavior, FractionalSharedDepthChangesSignalsWithoutChangingClocksOrRandomHistory)
{
    using synth1x::dsp::SharedModulationRuntime;
    for(int wave=0;wave<4;++wave)
    {
        SCOPED_TRACE(wave);
        auto a=sharedSettings(),b=a;
        a.lfos[0].dest=b.lfos[0].dest=synth1x::LfoDestination::Amplitude;
        a.lfos[0].wave=b.lfos[0].wave=wave;
        a.lfos[0].speed=b.lfos[0].speed=64.0f/127;
        a.lfos[0].amount=64.03125f/127;b.lfos[0].amount=64.0625f/127;
        SharedModulationRuntime first,second;prepare(first,a);prepare(second,b);
        bool differs=false,fractional=false;
        for(int block=0;block<512;++block)
        {
            advance(first,a);advance(second,b);
            for(int i=0;i<64;++i)
            {
                const float x=first.block().controls[0][i],y=second.block().controls[0][i];
                ASSERT_TRUE(std::isfinite(x));ASSERT_TRUE(std::isfinite(y));
                differs|=x!=y;fractional|=x!=std::trunc(x);
                EXPECT_GT(first.block().controlRemaining[0][i],0);
            }
            EXPECT_EQ(first.clock(0).counter,second.clock(0).counter);
            EXPECT_EQ(first.clock(0).period,second.clock(0).period);
            EXPECT_EQ(first.randomState().random.state,second.randomState().random.state);
        }
        EXPECT_TRUE(differs);EXPECT_TRUE(fractional);
    }
}

TEST(ModulationBehavior, FractionalRandomDepthPreservesSharedDrawSequenceAndKeySync)
{
    using namespace synth1x::dsp;
    for(int wave:{4,5})
    {
        SCOPED_TRACE(wave);
        auto a=sharedSettings(),b=a;
        a.lfos[0].dest=b.lfos[0].dest=synth1x::LfoDestination::Amplitude;a.lfos[0].wave=b.lfos[0].wave=wave;
        a.lfos[0].speed=b.lfos[0].speed=64.0f/127;
        a.lfos[0].amount=64.03125f/127;b.lfos[0].amount=64.0625f/127;
        LfoHistoryEvent load;load.kind=LfoHistoryEvent::Kind::Load;load.randomAdmitted=true;
        load.randomControls={{{4,wave==4 ? 3 : 4,64},{1,0,0}}};
        SharedModulationRuntime first,second;
        first.applyHistory(load,120);second.applyHistory(load,120);
        prepare(first,a);prepare(second,b);
        const auto note=synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100});
        first.trackKey(note,a);second.trackKey(note,b);
        bool differs=false,fractional=false;
        for(int block=0;block<512;++block)
        {
            advance(first,a);advance(second,b);
            for(int i=0;i<64;++i)
            {
                const auto x=first.block().controls[0][i],y=second.block().controls[0][i];
                ASSERT_TRUE(std::isfinite(x));ASSERT_TRUE(std::isfinite(y));
                differs|=x!=y;fractional|=x!=std::trunc(x);
            }
            EXPECT_EQ(first.randomState().random.state,second.randomState().random.state);
            EXPECT_EQ(first.clock(0).counter,second.clock(0).counter);
        }
        EXPECT_TRUE(differs);EXPECT_TRUE(fractional);
    }
}

TEST(ModulationBehavior, DisabledLfosRetainClockAndRandomHistoryWhenReenabled)
{
    using namespace synth1x::dsp;
    auto enabled=sharedSettings();
    LfoHistoryEvent load;
    load.kind=LfoHistoryEvent::Kind::Load;
    load.randomAdmitted=true;
    load.randomControls={{{3,3,64},{3,4,64}}};
    for(size_t slot=0;slot<enabled.lfos.size();++slot)
    {
        auto& lfo=enabled.lfos[slot];
        lfo.dest=synth1x::LfoDestination::Filter;
        lfo.wave=4+static_cast<int>(slot);
        lfo.speed=1.0f;
    }
    enabled.filterReceiver=true;
    auto disabled=enabled;
    disabled.filterReceiver=false;
    for(auto& lfo:disabled.lfos)lfo.on=false;

    SharedModulationRuntime continuous,toggled;
    continuous.applyHistory(load,120);
    toggled.applyHistory(load,120);
    prepare(continuous,enabled);
    prepare(toggled,disabled);
    const auto initialRandom=continuous.randomState().random.state;
    for(int block=0;block<64;++block)
    {
        advance(continuous,enabled);
        advance(toggled,disabled);
        EXPECT_EQ(continuous.randomState().random.state,toggled.randomState().random.state);
        for(size_t slot=0;slot<enabled.lfos.size();++slot)
            EXPECT_EQ(continuous.clock(slot).counter,toggled.clock(slot).counter);
    }
    ASSERT_NE(continuous.randomState().random.state,initialRandom);

    toggled.synchronize(enabled,48000);
    advance(continuous,enabled);
    advance(toggled,enabled);
    EXPECT_EQ(continuous.block().controls,toggled.block().controls);
    EXPECT_EQ(continuous.block().controlRemaining,toggled.block().controlRemaining);
}

TEST(ModulationBehavior, FractionalSharedRateSurvivesBothSlotsSyncAndRepeatedUpdates)
{
    using synth1x::dsp::SharedModulationRuntime;
    for(int slot:{0,1})
    {
        SCOPED_TRACE(slot);
        auto a=sharedSettings(),b=a;
        a.lfos[slot].speed=64.03125f/127;b.lfos[slot].speed=64.0625f/127;
        SharedModulationRuntime first,second;prepare(first,a);prepare(second,b);
        const float firstHz=first.clock(slot).targetHz,secondHz=second.clock(slot).targetHz;
        ASSERT_LT(firstHz,secondHz);
        bool differs=false;
        for(int block=0;block<256;++block)
        {
            advance(first,a);advance(second,b);
            const auto snapshot=first.clock(slot);
            first.synchronize(a,48000);second.synchronize(b,48000);
            EXPECT_EQ(first.clock(slot).counter,snapshot.counter);
            EXPECT_EQ(first.clock(slot).period,snapshot.period);
            EXPECT_EQ(first.clock(slot).currentHz,snapshot.currentHz);
            for(int i=0;i<64;++i)
                differs|=first.block().controls[slot][i]!=second.block().controls[slot][i];
        }
        EXPECT_TRUE(differs);
        for(bool sync:{true,false})
        {
            a.lfos[slot].tempoSync=b.lfos[slot].tempoSync=sync;
            first.applyHistory({synth1x::dsp::LfoHistoryEvent::Kind::TempoSync,slot,sync},120);second.applyHistory({synth1x::dsp::LfoHistoryEvent::Kind::TempoSync,slot,sync},120);
            first.synchronize(a,48000);second.synchronize(b,48000);
            EXPECT_EQ(first.clock(slot).rateDial,64.03125f);
            EXPECT_EQ(second.clock(slot).rateDial,64.0625f);
            if(sync)EXPECT_EQ(first.clock(slot).targetHz,second.clock(slot).targetHz);
            else {EXPECT_EQ(first.clock(slot).targetHz,firstHz);EXPECT_EQ(second.clock(slot).targetHz,secondHz);}
        }
    }
}

TEST(ModulationBehavior, SharedFreeRateUsesFloatClockStorage)
{
    auto settings=sharedSettings();
    settings.lfos[0].speed=64.0f/127;
    settings.lfos[1].speed=82.0f/127;
    synth1x::dsp::SharedModulationRuntime runtime;
    prepare(runtime,settings);
    for(int slot=0;slot<2;++slot)
    {
        const int dial=slot==0 ? 64 : 82;
        const long double expected=std::pow(1500.0L,static_cast<long double>(dial)/127.0L)/12.0L;
        const float actual=runtime.clock(slot).targetHz;
        EXPECT_NEAR(actual,static_cast<float>(expected),static_cast<float>(expected)*4*std::numeric_limits<float>::epsilon());
        static_assert(std::is_same_v<decltype(runtime.clock(slot).targetHz),float>);
        advance(runtime,settings);
        EXPECT_EQ(runtime.clock(slot).targetHz,actual);
    }
}

TEST(ModulationBehavior, DiagnosticClockWordsKeepTheirFloat32Format)
{
    auto processor=hostvalidation::processor();
    hostvalidation::load(*processor,hostvalidation::patch());processor->prepare(48000,64);
    for(size_t slot=0;slot<2;++slot)
    {
        std::array<uint32_t,7> words{};
        ASSERT_TRUE(synth1x::readNativeLfoClockWords(*processor,slot,words));
        const auto& clock=processor->engineForInspection().getNativeLfoClock(slot);
        EXPECT_EQ(std::bit_cast<float>(words[2]),static_cast<float>(clock.currentHz));
        EXPECT_EQ(std::bit_cast<float>(words[3]),static_cast<float>(clock.targetHz));
    }
}

TEST(ModulationBehavior, FirstHeldKeyResetsClockButOverlappingKeysDoNot)
{
    auto settings=sharedSettings();
    synth1x::dsp::SharedModulationRuntime runtime; prepare(runtime,settings);
    advance(runtime,settings); ASSERT_NE(runtime.clock(0).counter,0);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
    EXPECT_EQ(runtime.clock(0).counter,0);
    advance(runtime,settings); const auto phase=runtime.clock(0).counter;
    runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,67,uint8_t{100}),settings);
    EXPECT_EQ(runtime.clock(0).counter,phase);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOff(1,60),settings);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOff(1,67),settings);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,72,uint8_t{100}),settings);
    EXPECT_EQ(runtime.clock(0).counter,0);
}

TEST(ModulationBehavior, DisabledSharedClocksAdvanceAndEnablingKeepsTheirHistory)
{
    auto settings=sharedSettings(); for(auto& lfo:settings.lfos) lfo.on=false;
    synth1x::dsp::SharedModulationRuntime runtime; prepare(runtime,settings);
    const auto before=runtime.clock(0).counter;
    advance(runtime,settings);
    EXPECT_NE(runtime.clock(0).counter,before);
    const auto running=runtime.clock(0).counter;
    settings.lfos[0].on=true; runtime.synchronize(settings,48000);
    EXPECT_EQ(runtime.clock(0).counter,running);
    advance(runtime,settings); EXPECT_NE(runtime.clock(0).counter,running);
}

TEST(ModulationBehavior, ConsumerViewsAndBoundaryQueriesDoNotAdvanceClocks)
{
    auto settings=sharedSettings();
    synth1x::dsp::SharedModulationRuntime runtime; prepare(runtime,settings); advance(runtime,settings);
    static_assert(std::is_same_v<decltype(runtime.clock(0)),const synth1x::dsp::LfoClock&>);
    static_assert(std::is_same_v<decltype(runtime.block()),const synth1x::dsp::LfoBlock&>);
    const auto first=runtime.clock(0).counter,second=runtime.clock(1).counter;
    for(int i=0;i<32;++i)
    {
        EXPECT_GT(runtime.randomBoundary(64,settings),0);
        EXPECT_TRUE(std::isfinite(runtime.block().controls[0][i]));
        EXPECT_EQ(runtime.clock(0).counter,first); EXPECT_EQ(runtime.clock(1).counter,second);
    }
}

TEST(ModulationBehavior, OscillatorFmAndDualAmplitudeRoutesNestTheSecondLfoQuery)
{
    using namespace synth1x::dsp;
    struct Scenario { int first,second; bool firstOn,secondOn,nested; };
    const Scenario scenarios[]{
        {0,5,true,true,true},{1,5,true,true,true},{5,0,true,true,true},{5,1,true,true,true},
        {4,5,true,true,true},{5,4,true,true,true},{5,5,true,true,true},
        {3,3,true,true,true},
        {5,5,false,true,false},{5,3,true,true,false},
        {3,3,false,true,false},{3,3,true,false,false}
    };
    for(const auto& [first,second,firstOn,secondOn,nested]:scenarios)
    {
        SCOPED_TRACE(::testing::Message()<<first<<", "<<second<<", "<<firstOn<<", "<<secondOn);
        auto settings=sharedSettings();
        settings.pitchReceiver=first<=1 || second<=1;
        settings.pulseWidthReceiver=first==4 || second==4;
        settings.lfos[0].on=firstOn;
        settings.lfos[0].dest=static_cast<synth1x::LfoDestination>(first);
        settings.lfos[0].wave=2;
        settings.lfos[0].speed=.8f;
        settings.lfos[1].on=secondOn;
        settings.lfos[1].dest=static_cast<synth1x::LfoDestination>(second);
        settings.lfos[1].wave=0;
        settings.lfos[1].speed=.2f;
        SharedModulationRuntime runtime;prepare(runtime,settings);
        const LfoShape::DepthCurve secondLfo(settings.lfos[1].dest,fractionalDial(settings.lfos[1].amount));
        bool shorterFirstSpan=false;
        for(int block=0;block<8;++block)
        {
            const auto clock=runtime.clock(1);
            advance(runtime,settings);
            const auto& output=runtime.block();
            for(int i=0;i<64;)
            {
                const auto [value,span]=secondLfo.query(0,(clock.counter+i)%clock.period,clock.period,clock.step);
                const int ownSpan=span<0 ? 64-i : std::min(span,64-i);
                const int firstSpan=output.controlRemaining[0][i];
                shorterFirstSpan|=firstSpan<ownSpan;
                const int count=nested ? std::min(ownSpan,firstSpan) : ownSpan;
                ASSERT_GT(count,0);
                for(int frame=0;frame<count;++frame)
                {
                    EXPECT_EQ(output.controls[1][i+frame],value);
                    EXPECT_EQ(output.controlRemaining[1][i+frame],count-frame);
                }
                i+=count;
            }
        }
        EXPECT_TRUE(shorterFirstSpan);
    }
}

TEST(ModulationBehavior, FirstKeyDoesNotResetAnUnsynchronizedReceiver)
{
    auto settings=sharedSettings(); settings.lfos[0].keySync=false;
    synth1x::dsp::SharedModulationRuntime runtime; prepare(runtime,settings); advance(runtime,settings);
    const auto first=runtime.clock(0).counter; ASSERT_NE(first,0);
    runtime.trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
    EXPECT_EQ(runtime.clock(0).counter,first);
    EXPECT_EQ(runtime.clock(1).counter,0); // The second slot remains key synchronized.
}

TEST(ModulationBehavior, LoadRoutingRateRedispatchPrecedesTheSyncSetter)
{
    using synth1x::dsp::SharedModulationRuntime;
    for(bool oldSync:{false,true})for(bool nextSync:{false,true})
        for(int destination:{43,48})for(int routes:{1,2})for(int dial:{7,37,89})
            for(bool queued:{false,true})
    {
        SCOPED_TRACE(::testing::Message()<<oldSync<<' '<<nextSync<<' '<<destination<<' '<<routes<<' '<<dial<<' '<<queued);
        auto settings=sharedSettings();
        settings.midiRoutingLoadHistory=true;
        settings.midiRoutingControls={0,0,0,0};
        for(auto& lfo:settings.lfos){lfo.speed=0;lfo.keySync=false;lfo.tempoSync=oldSync;}
        SharedModulationRuntime loaded,explicitSetters;
        for(auto* runtime:{&loaded,&explicitSetters})
        {
            runtime->prepareBlock(64);
            runtime->synchronize(settings,44100);
            runtime->beginChunk(0);runtime->renderSpan(0,64,settings);
        }
        const int slot=destination==43 ? 0 : 1;
        settings.midiRoutingControls={45057,destination,routes==2 ? 45057 : 0,routes==2 ? destination : 0};
        settings.lfos[slot].speed=static_cast<float>(dial)/127.0f;
        settings.lfos[slot].tempoSync=nextSync;
        // Compare a full load with its explicit ordered setter protocol. MIDI
        // routes and the ordinary rate use the retained sync mode first.
        for(int call=0;call<routes+1;++call)explicitSetters.applyHistory({synth1x::dsp::LfoHistoryEvent::Kind::Rate,slot,dial},120);
        explicitSetters.applyHistory({synth1x::dsp::LfoHistoryEvent::Kind::TempoSync,slot,nextSync},120);
        if(queued)
        {
            synth1x::dsp::LfoHistoryEvent event;
            event.kind=synth1x::dsp::LfoHistoryEvent::Kind::LoadWithMidiRouting;event.a=slot==0 ? dial : 0;event.b=slot==1 ? dial : 0;
            event.routes=settings.midiRoutingControls;
            event.sync={settings.lfos[0].tempoSync,settings.lfos[1].tempoSync};
            loaded.applyHistory(event,120);
        }
        else{loaded.requestReload();loaded.synchronize(settings,44100);}
        const auto& expected=explicitSetters.clock(slot);const auto& actual=loaded.clock(slot);
        EXPECT_EQ(actual.counter,expected.counter);EXPECT_EQ(actual.period,expected.period);
        EXPECT_EQ(actual.currentHz,expected.currentHz);EXPECT_EQ(actual.targetHz,expected.targetHz);
        EXPECT_EQ(actual.step,expected.step);EXPECT_EQ(actual.rate,expected.rate);
    }
}

TEST(ModulationBehavior, EveryWaveformUsesBoundedPhysicalControlsAndReplaysItsHistory)
{
    using namespace synth1x::dsp;
    for(int wave=0;wave<6;++wave)for(int dest=0;dest<7;++dest)
    {
        SCOPED_TRACE(::testing::Message()<<wave<<" "<<dest);
        auto settings=sharedSettings();settings.lfos[0].wave=wave;settings.lfos[0].dest=static_cast<synth1x::LfoDestination>(dest);
        settings.lfos[0].amount=47.f/127;settings.lfos[0].speed=1;
        LfoHistoryEvent load;load.kind=LfoHistoryEvent::Kind::Load;load.randomAdmitted=true;
        load.randomControls={{{dest+1,wave==4 ? 3 : wave==5 ? 4 : 0,47},{1,0,0}}};
        SharedModulationRuntime first,replay;
        for(auto* runtime:{&first,&replay}){runtime->applyHistory(load,120);prepare(*runtime,settings);}
        const auto range=lfoDepthRange(static_cast<synth1x::LfoDestination>(dest),47);bool changes=false;float previous=0;
        for(int block=0;block<128;++block)
        {
            for(auto* runtime:{&first,&replay})advance(*runtime,settings);
            EXPECT_EQ(first.block().controls,replay.block().controls);
            for(int i=0;i<64;++i)
            {
                const float value=first.block().controls[0][i];
                ASSERT_TRUE(std::isfinite(value));ASSERT_GE(value,std::min(range.first,range.second));ASSERT_LE(value,std::max(range.first,range.second));
                changes|=value!=previous;previous=value;
            }
        }
        EXPECT_TRUE(changes);EXPECT_EQ(first.randomState().random.state,replay.randomState().random.state);
    }
}
TEST(ModulationBehavior, UnknownHistoryKeepsTheSameClockAndCrtProcessing)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();settings.lfos[0].wave=4;
    LfoHistoryEvent load;load.kind=LfoHistoryEvent::Kind::Load;load.randomAdmitted=true;load.randomControls={{{1,3,64},{1,0,0}}};
    SharedModulationRuntime known,unknown;
    for(auto* runtime:{&known,&unknown}){runtime->applyHistory(load,120);prepare(*runtime,settings);}
    unknown.invalidateRandomHistory();
    for(int block=0;block<64;++block)
    {
        if(block==17)for(auto* runtime:{&known,&unknown})runtime->trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
        for(auto* runtime:{&known,&unknown})advance(*runtime,settings);
        EXPECT_EQ(known.block().controls,unknown.block().controls);
        EXPECT_EQ(known.randomState().random.state,unknown.randomState().random.state);
    }
    EXPECT_FALSE(unknown.randomState().valid);EXPECT_TRUE(known.randomState().valid);
}
TEST(PanInputs, BothPreparedSlotsUseTheirOwnDepthAtTheOutputOffset)
{
    synth1x::RenderControls p;p.lfo1.on=p.lfo2.on=true;p.lfo1.dest=p.lfo2.dest=synth1x::LfoDestination::Pan;
    synth1x::dsp::LfoBlock block;block.startSample=100;
    block.controls[0].fill(19);block.controls[1].fill(23);
    const auto view=synth1x::render::outputPanControls(p,&block,103);
    EXPECT_EQ(view.values[0],block.controls[0].data()+3);
    EXPECT_EQ(view.values[1],block.controls[1].data()+3);
    EXPECT_TRUE(view.receivers[0].enabled);EXPECT_TRUE(view.receivers[1].enabled);
    EXPECT_FALSE(synth1x::render::outputPanControls(p,nullptr,103).available);
}
TEST(ModulationBehavior, SilentTailFragmentsDoNotChangeRetainedPhysicalOscillatorPhases)
{
    synth1x::SynthEngine first,second;
    for(auto* engine:{&first,&second})
    {
        auto& p=engine->getParams();p.osc1WaveIndex=1;p.oscMix=0;
        p.unisonVoices=2;p.polyphony=8;p.ampAttackSec=0;p.ampDecaySec=0;
        p.ampSustain=1;p.ampReleaseSec=.01f;p.filterEnvAmount=0;
        engine->prepareToPlay(44100,64);
    }
    const auto play=[](synth1x::SynthEngine& engine,int total)
    {
        for(int position=0;position<total;position+=64)
        {
            const int count=std::min(64,total-position);
            synth1x::audio::AudioBuffer<float> audio(2,count);audio.clear();
            synth1x::audio::MidiBuffer midi;
            if(position==0)midi.addEvent(synth1x::audio::MidiMessage::noteOn(1,65,uint8_t{93}),0);
            if(position==256)midi.addEvent(synth1x::audio::MidiMessage::noteOff(1,65),0);
            engine.render(audio,midi,0,count);
        }
    };
    for(int repeat=0;repeat<19;++repeat)
    {
        play(first,1536);play(second,1547);
        for(size_t core=0;core<8;++core)
        {
            std::array<uint32_t,9> a{},b{};
            ASSERT_TRUE(first.readCoreWords(core,a));ASSERT_TRUE(second.readCoreWords(core,b));
            for(size_t word=0;word<4;++word)EXPECT_EQ(a[word],b[word])<<repeat<<'/'<<core<<'/'<<word;
        }
    }
}

TEST(AmplitudeInputs, SubstepsFollowTheWaveWithoutChangingTheNativeGainOrClock)
{
    using namespace synth1x::dsp;
    constexpr int factor=8;
    for(int wave:{0,1,2,3,4,5})
    {
        SCOPED_TRACE(wave);
        SharedModulationSettings settings;
        settings.lfos[0]={true,wave,synth1x::LfoDestination::Amplitude,64.f/127,1.f,false,true};
        SharedModulationRuntime native,projected;
        projected.setOversamplingFactor(factor);
        const bool reset=wave==2 || wave==3;
        for(auto* runtime:{&native,&projected})
        {
            if(wave>=4)
            {
                LfoHistoryEvent load;
                load.kind=LfoHistoryEvent::Kind::Load;
                load.randomAdmitted=true;
                load.randomControls={{{4,wave-1,127},{1,0,0}}};
                runtime->applyHistory(load,120);
            }
            prepare(*runtime,settings);
            advance(*runtime,settings);
            advance(*runtime,settings);
            const auto& clock=runtime->clock(0);
            ASSERT_EQ(clock.currentHz,clock.targetHz);
            runtime->trackKey(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),settings);
            // Start the held saw/square query at full attenuation, one frame before reset.
            for(int left=reset ? clock.period-1 : 12;left>0;left-=64)
                runtime->renderSpan(0,std::min(left,64),settings);
            runtime->renderSpan(0,2,settings);
        }
        const auto base=synth1x::render::receiverLfos(&native.block(),0,settings.lfos[0],settings.lfos[1]);
        const auto view=synth1x::render::receiverLfos(&projected.block(),0,settings.lfos[0],settings.lfos[1]);
        EXPECT_EQ(base.ampEndpoints[0],nullptr);
        ASSERT_NE(view.ampEndpoints[0],nullptr);
        EXPECT_EQ(projected.clock(0).counter,native.clock(0).counter);
        EXPECT_EQ(projected.randomState().random.state,native.randomState().random.state);

        AmplitudeEnvelope env;
        env.setParameters(0,0,2048,0);
        env.noteOn();
        float unity;
        env.render(&unity,1);
        ASSERT_EQ(unity,1.f);
        auto oversampled=env;
        float held[2],first[2],step[2];
        const auto a=AmplitudeBlockRenderer::render({},base,env,2,held);
        const auto b=AmplitudeBlockRenderer::render({},view,oversampled,2,first,step,factor);
        EXPECT_EQ(oversampled.readGainState(),env.readGainState());
        EXPECT_EQ(b.signalDispatched,a.signalDispatched);
        EXPECT_EQ(b.advanceEffectClock,a.advanceEffectClock);
        if(reset)
        {
            ASSERT_EQ(held[1],0.f);
            EXPECT_NEAR(first[1],1.f,1e-6);
        }
        if(wave==3)
        {
            // A block can begin with the VCA already at zero. A square edge
            // within that held span must still reach the decimator.
            const auto closed=AmplitudeBlockRenderer::render({},base,env,2,held);
            const auto edge=AmplitudeBlockRenderer::render({},view,oversampled,2,first,step,factor);
            EXPECT_FALSE(closed.signalDispatched);
            EXPECT_TRUE(edge.signalDispatched);
            EXPECT_EQ(edge.advanceEffectClock,closed.advanceEffectClock);
            EXPECT_EQ(oversampled.readGainState(),env.readGainState());
        }
        const int period=native.clock(0).period;
        const auto& target=native.randomState().targets[0];
        for(int i=0;i<2;++i)for(int sub=0;sub<factor;++sub)
        {
            const double t=(reset ? (period-1+i)%period : 12+i)+double(sub)/factor;
            double gain;
            switch(wave)
            {
                case 0: gain=.5*(1+std::sin(2*std::numbers::pi*t/period));break;
                case 1: gain=t/(period/2);break;
                case 2: gain=1-t/period;break;
                case 3: gain=t<period/2 ? 1 : 0;break;
                case 4: gain=target.current/2048.;break;
                default: gain=1-(target.current+(target.previous-target.current)*t/period)/2048.;break;
            }
            EXPECT_NEAR(first[i]+sub*step[i],gain,2e-6)<<i<<'/'<<sub;
        }
    }
}

TEST(AmplitudeInputs, ASettledSineMuteKeepsTheGainAndEffectClockSilent)
{
    using namespace synth1x::dsp;
    LfoBlock block;
    block.controls[0][0]=2048;
    block.controlRemaining[0][0]=1;
    block.sineAmplitudeMute[0][0]=true;
    block.ampProjected[0]=true;
    block.ampEndpoints[0][0]=2048;
    block.ampEndpoints[0][1]=2047.5f;
    const auto view=synth1x::render::receiverLfos(&block,0,{true,0,synth1x::LfoDestination::Amplitude},{});
    AmplitudeEnvelope env;
    env.setParameters(0,0,2048,0);
    env.noteOn();
    float gain,step;
    const auto ramp=AmplitudeBlockRenderer::render({},view,env,1,&gain,&step,8);
    EXPECT_TRUE(ramp.advanceEffectClock);
    const auto mute=AmplitudeBlockRenderer::render({},view,env,1,&gain,&step,8);
    EXPECT_FALSE(mute.signalDispatched);
    EXPECT_FALSE(mute.advanceEffectClock);
    EXPECT_EQ(gain,0.f);
    EXPECT_EQ(step,0.f);
}

TEST(AmplitudeInputs, BothProjectedSlotsFollowTheGainRampThroughALiveEdit)
{
    using namespace synth1x::dsp;
    constexpr int frames=8,factor=4;
    LfoBlock block;
    for(int slot=0;slot<2;++slot)
    {
        block.ampProjected[slot]=true;
        block.ampEndpoints[slot].fill(1024.f);
        block.controls[slot].fill(1024.f);
        block.controlRemaining[slot][0]=frames;
    }
    const synth1x::LfoSettings lfo{true,0,synth1x::LfoDestination::Amplitude};
    const auto view=synth1x::render::receiverLfos(&block,0,lfo,lfo);
    AmplitudeEnvelope env;
    env.setParameters(0,0,2048,0);
    env.noteOn();
    float gain[frames],step[frames];
    AmplitudeBlockRenderer::render({},view,env,frames,gain,step,factor);
    ASSERT_EQ(gain[frames-1],.25f);
    env.setGainFactors(1.f,0.f);
    AmplitudeBlockRenderer::render({},view,env,frames,gain,step,factor);
    // Both slots still halve the gain as the envelope moves to its new target.
    EXPECT_NEAR(gain[0]+1.5f*step[0],.25f*7/8,1e-6f);
    EXPECT_LT(step[0],0.f);
    EXPECT_EQ(gain[frames-1],0.f);
    EXPECT_EQ(step[frames-1],0.f);
}

TEST(AmplitudeInputs, GainHorizonRetainsProgressAndCanBeInterruptedByANewTarget)
{
    const auto render=[](int block)
    {
        synth1x::dsp::AmplitudeEnvelope state(true);
        state.setParameters(0,0,2048,64);state.setGainFactors(1.0f,.35f);state.noteOn();
        std::vector<float> gains(512);
        const std::array<int,5> edges{{0,113,197,259,512}};
        for(size_t section=0;section+1<edges.size();++section)
        {
            state.setModulation(section==0 ? 384 : section==1 ? 1024 : 0,section==2 ? 512.5f : 0);
            for(int position=edges[section];position<edges[section+1];)
            {
                const int count=std::min(block,edges[section+1]-position);
                state.render(gains.data()+position,count,64);position+=count;
            }
        }
        EXPECT_GT(gains[31],gains[0]);
        EXPECT_NEAR(gains[63],.35f*(2048-384)/2048,1e-6f);
        EXPECT_NEAR(gains.back(),.35f,1e-6f);
        return gains;
    };
    const auto expected=render(64);
    for(int block:{1,3,17,127})
    {
        const auto actual=render(block);float difference=0;
        for(size_t i=0;i<actual.size();++i)difference=std::max(difference,std::abs(actual[i]-expected[i]));
        EXPECT_LT(difference,2e-6f)<<block;
    }
}

TEST(AmplitudeInputs, CompleteVoiceDispatchUsesItsDeclaredGainHorizon)
{
    for(int mode:{0,1,2})
    {
        synth1x::SynthEngine engine;auto& p=engine.getParams();
        p.unisonVoices=1;p.ampAttackSec=0;p.ampDecaySec=0;p.ampSustain=1;
        p.lfo1.on=mode!=0;p.lfo1.dest=mode==1 ? synth1x::LfoDestination::Oscillator2 : synth1x::LfoDestination::Amplitude;
        p.lfo1.amount=mode==2 ? .8f : 0;
        engine.prepareToPlay(44100,64);
        synth1x::audio::AudioBuffer<float> audio(2,1);audio.clear();
        synth1x::audio::MidiBuffer midi;
        midi.addEvent(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),0);
        engine.render(audio,midi,0,1);
        std::array<uint32_t,22> words{};ASSERT_TRUE(engine.readCoreFloatWords(0,words));
        float current{},target{};std::memcpy(&current,&words[0],sizeof(current));
        std::memcpy(&target,&words[1],sizeof(target));
        EXPECT_GT(target,0);EXPECT_FLOAT_EQ(current,target)<<mode;
    }
}

TEST(AmplitudeInputs, RepeatedGainSpansStopAtTheDeclaredEventBoundary)
{
    synth1x::dsp::AmplitudeEnvelope actual(true);
    actual.setParameters(0,0,2048,10000);actual.setGainFactors(1.0f,.4f);actual.noteOn();
    alignas(16) std::array<float,64> warm{};actual.render(warm.data(),64);actual.noteOff();
    auto expected=actual;
    alignas(16) std::array<float,100> got{},want{};
    int offset=0;
    for(int count:{10,64,26})
    {
        expected.render(want.data()+offset,count);
        offset+=count;
    }
    synth1x::dsp::AmplitudeBlockRenderer::render({0,10,64,100},{},actual,100,got.data());
    for(size_t i=0;i<got.size();++i)EXPECT_FLOAT_EQ(got[i],want[i])<<i;
    EXPECT_EQ(actual.getPhase(),expected.getPhase());
    EXPECT_EQ(actual.getCounter(),expected.getCounter());
    EXPECT_EQ(actual.getLevel(),expected.getLevel());
}

TEST(ModulationInputs, UnisonSharesMidpointFmTargetsUntilTheEnvelopeEnds)
{
    using namespace synth1x::dsp;
    OscillatorControlSettings config;
    config.envelopeFm=config.fmLfo=true;
    config.fmAmount=32.f/127.f;
    FilterEnvelope envelope;
    envelope.configure(2,4,64.f,0,0,false,true);
    envelope.noteOn();
    const auto ramp=envelope.modulationRamp();
    VoiceControlBuffer held{},lfo{};
    VoiceSpanBuffer spans{};
    constexpr int frames=8;
    for(int i=0;i<frames;++i)
    {
        spans[i]=frames-i;
        lfo[i]=i<4 ? 2.f : -3.f;
    }
    ReceiverLfoView view;
    view.available=true;
    view.receivers[0]={true,synth1x::LfoDestination::Fm};
    view.values[0]=lfo.data();
    view.remaining[0]=spans.data();
    OscillatorControlRenderer::FmTargets targets;
    FrequencyModulation first;
    FmControlBuffer output{};
    OscillatorControlRenderer::fm(config,view,first,frames,held,spans,output,nullptr,nullptr,&ramp,&targets);
    // Sample a two-frame linear attack and four-frame linear decay at their midpoints.
    const std::array<int,6> expected{16,48,56,40,24,8};
    ASSERT_EQ(targets.count,int(expected.size()));
    for(int i=0;i<targets.count;++i)
        EXPECT_EQ(targets.depth[i],FrequencyModulation::depth(32,expected[i]+int(lfo[i])));

    FrequencyModulation second;
    second.settle=false;
    second.current=second.target=4096.;
    second.elapsed=32;
    auto isolated=second;
    FmControlBuffer reference{};
    // Beyond the projected segment each core still consumes its own held input.
    held[6]=held[7]=7.f;
    OscillatorControlRenderer::fm(config,view,second,frames,held,spans,output,nullptr,nullptr,&ramp,&targets);
    OscillatorControlRenderer::fm(config,view,isolated,frames,held,spans,reference,nullptr,nullptr,&ramp);
    EXPECT_EQ(output[0].depth,4096.f);
    for(int i=0;i<frames;++i)
    {
        EXPECT_EQ(output[i].depth,reference[i].depth);
        EXPECT_EQ(output[i].targetActive,reference[i].targetActive);
    }
    EXPECT_EQ(second.target,FrequencyModulation::depth(32,4));
    EXPECT_EQ(second.current,isolated.current);
    EXPECT_EQ(second.remaining,isolated.remaining);
}

TEST(ModulationInputs, RingRetainsPhysicalFmSlewAndResumesWhenDisabled)
{
    using namespace synth1x::dsp;
    synth1x::RenderControls controls;controls.ringMod=1;controls.osc1FmAmount=0;
    auto config=synth1x::render::oscillatorControls(controls,44100,false);
    FrequencyModulation state;state.settle=false;state.current=state.target=4096.25f;
    state.elapsed=44;
    VoiceControlBuffer envelope{};FmControlBuffer fm{};VoiceSpanBuffer spans{};
    for(int i=0;i<256;++i)spans[i]=256-i;
    const auto held=OscillatorControlRenderer::fm(config,{},state,256,envelope,spans,fm);
    EXPECT_TRUE(held.hasFm);
    for(auto sample:fm)
    {
        EXPECT_EQ(sample.depth,4096.25f);
        EXPECT_FALSE(sample.targetActive);
    }
    EXPECT_EQ(state.target,0);EXPECT_EQ(state.current,4096.25f);
    EXPECT_EQ(state.remaining,44);EXPECT_EQ(state.elapsed,44);
    auto fromZero=state;fromZero.current=0;fromZero.remaining=0;
    config.fmAmount=.5f;
    const auto silent=OscillatorControlRenderer::fm(config,{},fromZero,256,envelope,spans,fm);
    EXPECT_FALSE(silent.hasFm);
    for(auto sample:fm)
    {
        EXPECT_EQ(sample.depth,0);
        EXPECT_TRUE(sample.targetActive);
    }
    EXPECT_EQ(fromZero.remaining,44);
    // A different physical core must still advance while this core uses Ring.
    auto independent=state;
    controls.ringMod=0;config=synth1x::render::oscillatorControls(controls,44100,false);
    OscillatorControlRenderer::fm(config,{},independent,256,envelope,spans,fm);
    EXPECT_EQ(independent.current,0);EXPECT_EQ(independent.remaining,0);
    EXPECT_EQ(state.current,4096.25f);EXPECT_EQ(state.remaining,44);
    OscillatorControlRenderer::fm(config,{},state,256,envelope,spans,fm);
    EXPECT_EQ(fm.front().depth,4096.25f);EXPECT_EQ(fm.back().depth,0);
    EXPECT_EQ(state.current,0);EXPECT_EQ(state.remaining,0);
}

TEST(ModulationInputs, GlidePublishesNestedFmDispatchSpansWithoutChangingPitch)
{
    using namespace synth1x::dsp;
    OscillatorControlSettings config;config.portamentoDial=40;config.applyPortamento=true;
    Portamento state;state.setDuration(Portamento::timeSeconds(40),44100);
    state.note=60;state.setNote(72,true);
    auto reference=state;
    VoiceSpanBuffer spans{};VoiceControlBuffer pitch{},expected{};
    // Two upstream regions: glide must retain their boundary while refining it.
    for(int i=0;i<64;++i)spans[i]=(i<45 ? 45 : 64)-i;
    std::vector<int> ends;int position=0;
    for(int frames:{45,19})reference.render(frames,[&](float value,int count){
        std::fill_n(expected.data()+position,count,value);position+=count;ends.push_back(position);
    });
    OscillatorControlRenderer::glide(config,{},state,64,spans,pitch);
    int begin=0;for(int end:ends){for(int i=begin;i<end;++i){EXPECT_EQ(spans[i],end-i);EXPECT_EQ(pitch[i],expected[i]);}begin=end;}
    ASSERT_GT(ends.size(),2u);EXPECT_EQ(state.elapsed,reference.elapsed);
    // A pending FM transition must see the first glide request horizon, not 64.
    config.fmAmount=0;FrequencyModulation fm;fm.settle=false;fm.current=fm.target=1024.5f;
    fm.elapsed=44;VoiceControlBuffer envelope{},manual{};FmControlBuffer actual{};
    auto expectedFm=fm;position=0;begin=0;
    for(int end:ends){expectedFm.render(0,end-begin,44100,[&](float value){manual[position++]=value;});begin=end;}
    OscillatorControlRenderer::fm(config,{},fm,64,envelope,spans,actual);
    for(int i=0;i<64;++i)EXPECT_EQ(actual[i].depth,manual[i]);
    EXPECT_EQ(fm.elapsed,expectedFm.elapsed);EXPECT_EQ(fm.remaining,expectedFm.remaining);
}

TEST(ModulationBehavior, FmMidpointsFollowTheSawWithoutChangingHeldControls)
{
    using namespace synth1x::dsp;
    auto settings=sharedSettings();
    settings.fmReceiver=true;
    auto& lfo=settings.lfos[0];
    lfo.dest=synth1x::LfoDestination::Fm;
    lfo.wave=2;
    lfo.amount=lfo.speed=1.f;
    SharedModulationRuntime native,projected;
    prepare(native,settings);
    prepare(projected,settings);
    projected.setOversamplingFactor(8);
    const auto clock=projected.clock(0);
    advance(native,settings);
    advance(projected,settings);
    EXPECT_EQ(native.block().controls,projected.block().controls);
    EXPECT_FALSE(native.block().midpointActive[0]);
    ASSERT_TRUE(projected.block().midpointActive[0]);
    const float depth=LfoShape::DepthCurve(lfo.dest,127.f).projectedDepth();
    for(int i=0;i<64;++i)
    {
        const double tick=(clock.counter+i)%clock.period+.5;
        EXPECT_FLOAT_EQ(projected.block().oscillatorMidpoints[0][i],depth*float(1.-tick/clock.period));
    }
}
