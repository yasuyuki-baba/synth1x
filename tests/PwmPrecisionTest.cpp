#include <gtest/gtest.h>
#include "dsp/FilterEnvelope.h"
#include "dsp/OscillatorAudioRenderer.h"
#include <array>
#include <bit>
#include <cmath>

namespace {
synth1x::WaveTableBank pulseBank()
{
    synth1x::WaveTableBank bank;
    for(int shape:{0,5})
    {
        synth1x::ShapeTables table;table.infos.push_back({0,2048,100000});
        for(int i=0;i<2048;++i)table.data.push_back(static_cast<float>(std::sin(2*std::acos(-1.f)*i/2048)));
        bank.setShapeTables(shape,std::move(table));
    }
    return bank;
}
}

TEST(PwmPrecision, MovingPulseAndHeldFmMatchIndependentReadsAcrossWrap)
{
    using namespace synth1x::dsp;
    std::array<float,2048*synth1x::WaveTableBank::fineDensity> table;
    for(size_t i=0;i<table.size();++i)table[i]=(int(i*73%251)-125)/128.f;
    const auto held=PulseWidthRead::prepare(1011.25f);
    const Oscillator::WaveRead read{table.data(),0.f,held.low*WaveTableRead::phaseStep,held.fraction};
    const auto bits=[](float x){return std::bit_cast<uint32_t>(x);};
    for(bool fine:{false,true})
    for(uint32_t phase:{0u,1u,0xffffu,0x426ab12u,kPhaseMask27,0xffffffffu})
    {
        const auto linear=[&](uint32_t offset) {
            const auto p=phase+offset*WaveTableRead::phaseStep;
            return fine ? WaveTableRead::linear<WaveTableRead::FractionScale::beforeMultiply,
                synth1x::WaveTableBank::fineBits>(table.data(),p) : WaveTableRead::linear(table.data(),p);
        };
        const auto* wave=fine ? table.data() : nullptr;
        const float expectedDrive=held.fromSaw<true>(linear(0),linear);
        EXPECT_EQ(bits(read.fineAt(wave,phase)),bits(expectedDrive));
        for(float bins:{10.f,10.125f,10.3125f,1024.f,2036.875f,2036.9375f,2037.f})
        {
            const auto width=PulseWidthRead::prepare(bins);
            const auto step=fine ? WaveTableRead::phaseStep/synth1x::WaveTableBank::fineDensity
                                 : WaveTableRead::phaseStep;
            const auto sample=[&](int offset) {
                const auto p=phase+offset*step;
                const auto i=(p/step)%(kPhaseScale27/step);
                const auto next=(i+1)%(kPhaseScale27/step);
                return table[i]+(table[next]-table[i])*(float(p%step)/step);
            };
            const float offset=fine ? bins*synth1x::WaveTableBank::fineDensity : bins;
            const int lo=static_cast<int>(offset);
            const float a=.5f*(sample(0)-sample(lo)),b=.5f*(sample(0)-sample(lo+1));
            const float expected=a+(b-a)*(offset-lo);
            float drive=0.f;
            EXPECT_EQ(bits(read.pulseAt(wave,phase,width,&drive)),bits(expected));
            EXPECT_EQ(bits(read.pulseAt(wave,phase,width)),bits(expected));
            EXPECT_EQ(bits(drive),bits(expectedDrive));
        }
    }
}

TEST(PwmPrecision, SourceKnotsKeepCompatibleWidthAndModulationValues)
{
    using M=synth1x::dsp::ModulationEnvelope;
    for(int dial=0;dial<=127;++dial)for(float control:{-512.f,-128.f,-1.f,0.f,.125f,1.f,127.f,128.f,512.f})
    {
        const float expected=M::pulseWidthBins(dial*(1.f/127.f),control);
        EXPECT_DOUBLE_EQ(M::pulseWidthForDial(synth1x::dsp::fractionalDial(dial/127.f),control),expected);
        EXPECT_DOUBLE_EQ(M::pulseWidthForDial(synth1x::dsp::fractionalDial(dial*(1.f/127.f)),control),expected);
    }
    EXPECT_EQ(M::pulseWidthForDial(64,0),516);
    EXPECT_EQ(M::pulseWidthForDial(65,0),524);
    EXPECT_EQ(M::pulseWidthForDial(0,-128),10);
    EXPECT_EQ(M::pulseWidthForDial(127,128),2037);
}

TEST(PwmPrecision, BaseWidthEditsNoLongerPlateauBetweenSourceDials)
{
    using M=synth1x::dsp::ModulationEnvelope;
    float previous=516;
    for(float dial:{64.01f,64.05f,64.1f,64.125f,64.25f,64.75f})
    {
        const float value=M::pulseWidthForDial(dial,0);
        EXPECT_DOUBLE_EQ(value,516+8*(dial-64));EXPECT_GT(value,previous);previous=value;
    }
}

TEST(PwmPrecision, BothCoordinatesRemainContinuousAtCompatibleKnots)
{
    using M=synth1x::dsp::ModulationEnvelope;
    for(float dial:{1.f,32.f,64.f,96.f,126.f})for(float control:{-128.f,-1.f,0.f,1.f,127.f,128.f})
    {
        const float exact=M::pulseWidthForDial(dial,control);
        for(float epsilon:{-.00001f,.00001f})
        {
            EXPECT_NEAR(M::pulseWidthForDial(dial+epsilon,control),exact,.001f);
            EXPECT_NEAR(M::pulseWidthForDial(dial,control+epsilon),exact,.001f);
        }
    }
}

TEST(PwmPrecision, FastDecayFollowsTheSignedCurveThroughHeldStepsAndEarlyZero)
{
    using namespace synth1x::dsp;
    for(bool negative:{false,true})
    {
        FilterEnvelope envelope;
        envelope.configure(24,512,64.f,0.f,0,negative);
        envelope.noteOn();
        int offset=0;
        for(int count:{64,64,192,192,64})
        {
            // The native receiver slows down and reaches zero before the sweep ends.
            if(offset==128)ASSERT_GT(envelope.getStep(),1);
            if(offset==320)ASSERT_EQ(envelope.getPhase(),FilterEnvelope::Phase::Sustain);
            const auto ramp=envelope.modulationRamp();
            for(int i=0;i<count;++i)
            {
                const int elapsed=offset+i-24;
                ASSERT_EQ(ramp.active(i),elapsed<512);
                if(elapsed>=512)continue;
                if(elapsed<0)continue;
                for(double edge:{0.,.125,.5,1.})
                {
                    const double t=(elapsed+edge)/512.0;
                    const double expected=(negative ? -64.0 : 64.0)*(1.0-t)*std::exp(-8.0*t);
                    EXPECT_NEAR(ramp.levelAt(i+edge),expected,1.e-5);
                }
            }
            envelope.render(count,[](float,int){});
            offset+=count;
        }
    }
}

TEST(PwmPrecision, DirectPulseWidthsFollowTheSignedDecayInsideOneControlKnot)
{
    using namespace synth1x::dsp;
    const auto bank=pulseBank();
    for(bool negative:{false,true})for(int factor:{2,4,8,16})
    {
        FilterEnvelope envelope;
        envelope.configure(24,512,40.f,0.f,0,negative);
        envelope.noteOn();
        envelope.render(24,[](float,int){});
        const auto ramp=envelope.modulationRamp();
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={1,1};
        const OscillatorAudioSettings config{.pulseEnvelope=true,.pulseWidth=1.f};
        const OscillatorAudioInput input{.firstFrequency=220.f,.secondFrequency=330.f,.mix=.5f};
        OscillatorAudioRenderer::ModulationFrame shared;
        std::array<float,16> samples{};
        OscillatorAudioRenderer::process(osc,config,input,{},0,&bank,samples.data(),factor,&ramp,&shared);
        ASSERT_EQ(shared.position,0);
        for(int k=0;k<factor;++k)
        {
            // At maximum base width, each signed control unit moves the saw by eight bins.
            const double t=(k+1.)/(factor*512.);
            const double level=(negative ? -40. : 40.)*(1.-t)*std::exp(-8.*t);
            const auto width=shared.widths[k];
            EXPECT_NEAR(width.low+width.fraction,1024.+8.*level,1.25e-4);
        }
    }
}

TEST(PwmPrecision, RetriggerResumesTheFractionalTailAcrossTheNextPeak)
{
    using namespace synth1x::dsp;
    FilterEnvelope envelope;
    envelope.configure(24,512,64.f,0.f,0);
    envelope.noteOn();
    envelope.render(320,[](float,int){});
    ASSERT_EQ(envelope.getLevel(),0.f);
    const double t=(320-24)/512.0;
    const double tail=64.0*(1.0-t)*std::exp(-8.0*t);
    ASSERT_NEAR(envelope.modulationRamp().levelAt(0),tail,1.e-5);
    envelope.noteOn();
    EXPECT_EQ(envelope.getCounter(),0);
    const auto restarted=envelope.modulationRamp();
    ASSERT_TRUE(restarted.active(0));
    EXPECT_NEAR(restarted.levelAt(0),tail,1.e-5);
    // The fractional restart places the peak between two host samples.
    const double peakTime=24.*(1.-tail/64.);
    EXPECT_NEAR(restarted.levelAt(peakTime-.0625),64.*(1.-.0625/24.),1.e-5);
    EXPECT_FLOAT_EQ(restarted.levelAt(peakTime),64.f);
    const double elapsed=(24.-peakTime)/512.;
    EXPECT_NEAR(restarted.levelAt(24),64.*(1.-elapsed)*std::exp(-8.*elapsed),1.e-5);
    envelope.reset();
    EXPECT_FALSE(envelope.modulationRamp().active(0));
}

TEST(PwmPrecision, SlowPulseKeepsItsPositionAcrossAttackAndDecayTimeEdits)
{
    using namespace synth1x::dsp;
    FilterEnvelope envelope;
    envelope.configure(2048,4096,2.f,0.f,0,true);
    envelope.noteOn();
    envelope.render(512,[](float,int){});
    ASSERT_EQ(envelope.getLevel(),0.f);
    ASSERT_TRUE(envelope.modulationRamp().active(0));
    EXPECT_FLOAT_EQ(envelope.modulationRamp().levelAt(0),-.5f);
    envelope.configure(4096,4096,2.f,0.f,0,true);
    const auto attack=envelope.modulationRamp();
    EXPECT_FLOAT_EQ(attack.levelAt(0),-.5f);
    EXPECT_FLOAT_EQ(attack.levelAt(128),-.5625f);

    // The audible attack now has 3072 frames left. The native one has 3584.
    envelope.render(3584,[](float,int){});
    ASSERT_GT(envelope.getStep(),1);
    EXPECT_NEAR(envelope.modulationRamp().levelAt(0),-1.75*std::exp(-1.),1.e-6);
    envelope.render(512,[](float,int){});
    ASSERT_EQ(envelope.getPhase(),FilterEnvelope::Phase::Sustain);
    envelope.configure(4096,8192,2.f,0.f,0,true);
    const auto decay=envelope.modulationRamp();
    ASSERT_TRUE(decay.active(0));
    EXPECT_NEAR(decay.levelAt(0),-1.5*std::exp(-2.0),1.e-6);
    envelope.render(2048,[](float,int){});
    EXPECT_NEAR(envelope.modulationRamp().levelAt(0),-std::exp(-4.0),1.e-6);
    envelope.noteOff();
    EXPECT_FALSE(envelope.modulationRamp().active(0));
}

TEST(PwmPrecision, RepeatedNotesDoNotExposeTheHeldLevelAfterThePulseSweepEnds)
{
    using namespace synth1x::dsp;
    FilterEnvelope envelope;
    envelope.configure(4096,512,2.f,0.f,0);
    envelope.noteOn();
    envelope.render(3072,[](float,int){});
    for(float expected:{1.5f,1.75f})
    {
        envelope.noteOn();
        EXPECT_EQ(envelope.getCounter(),2048);
        const auto ramp=envelope.modulationRamp();
        ASSERT_TRUE(ramp.active(0));
        EXPECT_FLOAT_EQ(ramp.levelAt(0),expected);
        envelope.render(512,[](float,int){});
    }
    envelope.render(512,[](float,int){});
    ASSERT_EQ(envelope.getLevel(),1.f);
    const auto finished=envelope.modulationRamp();
    ASSERT_TRUE(finished.active(0));
    EXPECT_EQ(finished.levelAt(0),0.f);
    envelope.configure(24,512,2.f,0.f,0);
    const auto shorter=envelope.modulationRamp();
    ASSERT_TRUE(shorter.active(0));
    EXPECT_EQ(shorter.levelAt(0),0.f);
}

TEST(PwmPrecision, SwitchingFromLinearFmToPulseUsesTheCurrentStage)
{
    using namespace synth1x::dsp;
    for(int frames:{50,220})
    {
        FilterEnvelope envelope;
        envelope.configure(100,480,64,0,0,false,true);
        envelope.noteOn();
        envelope.render(frames,[](float,int){});
        envelope.configure(100,480,64,0,0);
        const auto pulse=envelope.modulationRamp();
        ASSERT_TRUE(pulse.active(0));
        EXPECT_FLOAT_EQ(pulse.levelAt(0),frames==50 ? 32.f : 48.f*std::exp(-2.f));
    }
}

TEST(PwmPrecision, SwitchingToLinearFmAfterNativeZeroDiscardsThePulseTail)
{
    using namespace synth1x::dsp;
    FilterEnvelope envelope;
    envelope.configure(24,512,64.f,0.f,0);
    envelope.noteOn();
    envelope.render(320,[](float,int){});
    ASSERT_EQ(envelope.getPhase(),FilterEnvelope::Phase::Sustain);
    ASSERT_GT(envelope.modulationRamp().levelAt(0),0.f);
    envelope.configure(24,512,64.f,0.f,0,false,true);
    EXPECT_FALSE(envelope.modulationRamp().active(0));
    envelope.noteOn();
    EXPECT_EQ(envelope.modulationRamp().levelAt(0),0.f);
}

TEST(PwmPrecision, SharedUnisonWidthsKeepPerCorePhaseAndFmDrive)
{
    using namespace synth1x::dsp;
    const auto bank=pulseBank();
    FilterEnvelope envelope;
    envelope.configure(32,2048,2,0,0);
    envelope.noteOn();
    const auto ramp=envelope.modulationRamp();
    const OscillatorAudioSettings config{.pulseEnvelope=true,.pulseWidth=64.f/127.f,.correctFmPhase=true};
    OscillatorAudioRenderer::ModulationFrame shared;
    std::array<OscillatorSection,2> separate,cached;
    for(auto* pair:{&separate,&cached})
        for(auto& osc:*pair)
        {
            osc.prepare({48000,64,2});
            osc.params={1,1};
        }
    for(int frame=0;frame<96;++frame)for(int slot:{0,1})
    {
        const OscillatorAudioInput input{.firstFrequency=220.f+slot,.secondFrequency=330.f-slot,
            .mix=.3f,.envelope=float(slot+1),.fm={1048576.f,true},
            .pulseControl=slot && frame>=64 ? .25f : 0.f};
        std::array<float,8> a,b;
        OscillatorAudioRenderer::process(separate[slot],config,input,{},frame,&bank,a.data(),8,&ramp);
        OscillatorAudioRenderer::process(cached[slot],config,input,{},frame,&bank,b.data(),8,&ramp,&shared);
        ASSERT_EQ(a,b);
        ASSERT_EQ(separate[slot].readPhaseWords(),cached[slot].readPhaseWords());
        ASSERT_EQ(separate[slot].getSyncPhase(),cached[slot].getSyncPhase());
    }
}

TEST(PwmPrecision, OrdinaryAndStackAudioAdaptersRetainSmallBaseEditsWithoutClockChanges)
{
    const auto bank=pulseBank();
    for(float stack:{0.f,32.f})for(bool receiver:{false,true})
    {
        synth1x::dsp::OscillatorSection first,second;
        for(auto* oscillator:{&first,&second})
        {
            oscillator->prepare({44100,64,2});oscillator->stackDial=stack;
            oscillator->params.osc1Wave=1;oscillator->params.osc2Wave=0;
        }
        synth1x::dsp::OscillatorAudioSettings config{};
        config.pulseReceiver=receiver;
        synth1x::dsp::OscillatorAudioInput input{};
        input.firstFrequency=input.secondFrequency=261.625f;
        bool audioDiffers=false;
        for(int frame=0;frame<512;++frame)
        {
            config.pulseWidth=input.pulseWidth=64.01f*(1.f/127.f);
            const float a=synth1x::dsp::OscillatorAudioRenderer::process(first,config,input,{},0,&bank);
            config.pulseWidth=input.pulseWidth=64.1f*(1.f/127.f);
            const float b=synth1x::dsp::OscillatorAudioRenderer::process(second,config,input,{},0,&bank);
            EXPECT_TRUE(std::isfinite(a));EXPECT_TRUE(std::isfinite(b));audioDiffers|=a!=b;
            EXPECT_EQ(first.getOsc1Phase(),second.getOsc1Phase());
        }
        EXPECT_TRUE(audioDiffers)<<"stack="<<stack<<" receiver="<<receiver;
    }
}

TEST(PwmPrecision, DirectAndExplicitCoordinateEntryPointsAgree)
{
    const auto bank=pulseBank();
    for(float stack:{0.f,32.f})for(float dial:{0.f,64.f,64.125f,127.f})
    {
        synth1x::dsp::OscillatorSection direct,explicitCoordinate;
        for(auto* oscillator:{&direct,&explicitCoordinate})
        {
            oscillator->prepare({44100,64,2});oscillator->stackDial=stack;
            oscillator->params.osc1Wave=1;oscillator->params.osc2Wave=1;
        }
        const float width=dial*(1.f/127.f);
        const float bins=synth1x::dsp::ModulationEnvelope::pulseWidthForDial(synth1x::dsp::fractionalDial(width),0);
        for(int frame=0;frame<256;++frame)
        {
            EXPECT_EQ(direct.processSample({.firstFrequency=220, .secondFrequency=330,
                    .pulseWidth=width, .mix=.25f, .bank=&bank}),
                explicitCoordinate.processSample({.firstFrequency=220, .secondFrequency=330,
                    .pulseWidth=width, .mix=.25f, .bank=&bank, .pulseWidthBins=bins}));
            EXPECT_EQ(direct.getOsc1Phase(),explicitCoordinate.getOsc1Phase());
        }
    }
}

TEST(PwmPrecision, CommonReadPreservesIntegralOffsetsAndWrapsWithoutAdvancingPhase)
{
    const auto bank=pulseBank();synth1x::dsp::Oscillator oscillator;
    oscillator.setSampleRate(44100);oscillator.updatePhaseIncrement(220);
    oscillator.setPhaseFixed27(0x07ff8000u);
    const auto phase=oscillator.getPhaseFixed27();
    const auto [saw, size] = bank.getNativeTableFor(5, 220.f);
    ASSERT_NE(saw, nullptr);
    ASSERT_EQ(size, 2048u);
    const auto readSaw = [&](uint32_t position) {
        const auto index = (position >> 16) % size;
        const float fraction = static_cast<float>(position & 0xffffu) / 65536.f;
        return saw[index] + fraction * (saw[(index + 1) % size] - saw[index]);
    };
    const auto pulseAtOffset = [&](uint32_t offset) {
        return .5f * (readSaw(phase) - readSaw(phase + (offset << 16)));
    };
    for(float bins:{10.f,10.25f,516.f,516.25f,2037.f})
    {
        const auto sample=[](uint32_t offset){return static_cast<float>(offset*offset);};
        const auto low=static_cast<uint32_t>(bins);
        const float expected=static_cast<float>(sample(low))+(sample(low+1)-sample(low))*static_cast<float>(bins-low);
        EXPECT_EQ(synth1x::dsp::PulseWidthRead::interpolate(bins,sample),expected);
        const float a=pulseAtOffset(low);
        const float b=pulseAtOffset(low+1);
        EXPECT_EQ(oscillator.readSample(1,.5f,0,&bank,bins),a+(b-a)*static_cast<float>(bins-low));
        EXPECT_EQ(oscillator.getPhaseFixed27(),phase);
    }
}

TEST(PwmPrecision, WidthConversionIsIndependentOfPriorControlAndLifecycleEdits)
{
    using namespace synth1x::dsp;
    OscillatorSection oscillator;
    oscillator.prepare({44100,64,2});
    oscillator.resetPhase(.375f);
    // Repeated controls, base-only edits, modulation-only edits and reversions
    // must all resolve the same fractional coordinates as a fresh conversion.
    const std::array<std::array<float,2>,9> edits{{
        {64.0f/127.0f,0},{64.0f/127.0f,0},{64.125f/127.0f,0},
        {64.125f/127.0f,28.875f},{64.125f/127.0f,-17.25f},{65.5f/127.0f,-17.25f},
        {64.0f/127.0f,0},{0,-128},{1,128}}};
    const auto phase=oscillator.readPhaseWords();
    for(const auto& edit:edits)
    {
        const float expected=ModulationEnvelope::pulseWidthForDial(fractionalDial(edit[0]),edit[1]);
        EXPECT_DOUBLE_EQ(oscillator.resolvePulseWidth(edit[0],edit[1]),expected);
        EXPECT_EQ(oscillator.readPhaseWords(),phase);
    }
    oscillator.reset();oscillator.prepare({96000,128,2});
    for(const auto& edit:edits)
        EXPECT_DOUBLE_EQ(oscillator.resolvePulseWidth(edit[0],edit[1]),
            ModulationEnvelope::pulseWidthForDial(fractionalDial(edit[0]),edit[1]));
}
