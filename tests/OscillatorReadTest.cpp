#include <gtest/gtest.h>
#include "dsp/OscillatorAudioRenderer.h"
#include "dsp/FmTables.h"
#include "dsp/AudioOversampler.h"
#include "dsp/OscillatorTables.h"
#include "dsp/StackTableData.h"
#include "render/VoiceAudioConfiguration.h"
#include <bit>
#include <cmath>

namespace {
synth1x::WaveTableBank generatedBank()
{
    synth1x::WaveTableBank bank;
    for(int shape:{0,2,3,5})
    {
        synth1x::ShapeTables table;table.infos.push_back({0,2048,100000});
        for(int i=0;i<2048;++i)
        {
            const double phase=i/2048.;
            const double value=(shape==0 || shape==5) ? 2*phase-1 : shape==2 ? (phase<.5 ? 4*phase-1 : 3-4*phase) : std::sin(phase*2*std::acos(-1.));
            table.data.push_back(static_cast<float>(value));
        }
        bank.setShapeTables(shape,std::move(table));
    }
    return bank;
}
}


TEST(OscillatorRead, DirectTablesPreserveTheNativeCycleInEveryFrequencyBand)
{
    using namespace synth1x::dsp;
    const std::vector<float> native(oscillatorSine.begin(),oscillatorSine.end());
    constexpr auto density=StackTableData::length/StackTableData::nativeLength;
    const auto bits = [](float value) { return std::bit_cast<uint32_t>(value); };
    const auto saw=buildNativeSaw(native);
    const auto triangle=buildNativeTriangle(native);
    ASSERT_EQ(saw.data.size()*density,StackTableData::bandSamples);
    for(size_t i=0;i<native.size();++i)
    {
        ASSERT_EQ(native[i],StackTableData::sine[i*density]);
        ASSERT_EQ(bits(StackTableData::nativeSine[i]),bits(StackTableData::sine[i*density]));
    }
    for(const auto& band:saw.infos)
        for(size_t i=0;i<band.length;++i)
        {
            const auto index=band.offset+i;
            ASSERT_EQ(saw.data[index],StackTableData::saw[index*density]);
            ASSERT_EQ(triangle.data[index],StackTableData::triangle[index*density]);
            ASSERT_EQ(bits(StackTableData::nativeSaw[index]),bits(StackTableData::saw[index*density]));
            ASSERT_EQ(bits(StackTableData::nativeTriangle[index]),bits(StackTableData::triangle[index*density]));
            ASSERT_EQ(bits(StackTableData::nativeSquare[index]),bits(StackTableData::square[index*density]));
            const auto opposite=band.offset+((i+band.length/2)&(band.length-1));
            ASSERT_EQ(.5f*(saw.data[index]-saw.data[opposite]),StackTableData::square[index*density]);
        }
}

TEST(OscillatorRead, EveryTableReadUsesAdjacentSamplesWithoutAdvancingPhase)
{
    for(double rate:{44100.,96000.})
    {
        const auto bank=generatedBank();
        for(int shape:{0,2,3})for(float frequency:{55.f,261.625f,4000.f})
        {
            synth1x::dsp::Oscillator oscillator;oscillator.setSampleRate(rate);
            oscillator.updatePhaseIncrement(frequency);
            for(unsigned bin:{0u,31u,511u,1023u,2047u})
            {
                oscillator.setPhaseFixed27(bin<<16);
                const float first=oscillator.readSample(shape,.5f,0,&bank);
                oscillator.setPhaseFixed27(((bin+1)&2047u)<<16);
                const float second=oscillator.readSample(shape,.5f,0,&bank);
                for(unsigned fraction:{0u,8192u,32768u,57344u})
                {
                    const unsigned phase=(bin<<16)|fraction;oscillator.setPhaseFixed27(phase);
                    const float weight=static_cast<float>(fraction)/65536.f;
                    EXPECT_EQ(oscillator.readSample(shape,.5f,0,&bank),first+weight*(second-first));
                    EXPECT_EQ(oscillator.getPhaseFixed27(),phase);
                }
            }
        }
    }
}

TEST(OscillatorRead, ReplacingTablesOrAliasBorderInvalidatesSelection)
{
    synth1x::WaveTableBank bank;
    synth1x::dsp::Oscillator osc;
    osc.updatePhaseIncrement(440.0f);
    const auto tables=[](float lower,float upper) {
        synth1x::ShapeTables result;
        result.infos={{0,2048,300.0f},{2048,2048,1000.0f}};
        result.data.resize(2048,lower);
        result.data.resize(4096,upper);
        return result;
    };
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),0.0f);
    bank.setShapeTables(3,tables(1.0f,2.0f));
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),2.0f);
    bank.setAliasBorderHz(400.0f);
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),1.0f);
    bank.setShapeTables(3,tables(3.0f,4.0f));
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),3.0f);
    bank.setAliasBorderHz(1000.0f);
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),4.0f);
    osc.updatePhaseIncrement(200.0f);
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),3.0f);
    osc.setSampleRate(96000.0f);
    osc.updatePhaseIncrement(440.0f);
    EXPECT_EQ(osc.readSample(3,.5f,0,&bank),4.0f);
}

TEST(OscillatorRead, MovingPitchKeepsNativeTableBoundariesForMainAndSub)
{
    using namespace synth1x::dsp;
    synth1x::WaveTableBank bank;
    bank.loadNative(48000.f);
    Oscillator osc;
    SubOscillator::TableCache sub;
    const auto check=[&](int wave,float hz) {
        osc.updatePhaseIncrement(hz);
        const int shape=wave==1 ? 5 : wave;
        const float* expected=bank.getNativeTableFor(shape,hz).first;
        EXPECT_EQ(osc.prepareRead(wave,.5f,&bank,512.f).table,expected);
        EXPECT_EQ(sub.select(bank,shape,hz,true),expected);
    };
    for(int wave:{0,1,2})
        for(float border:oscillatorBorders)
        {
            const float below=std::nextafter(border,0.f);
            const float above=std::nextafter(border,24000.f);
            for(float hz:{below,border,above,below})check(wave,hz);
        }

    // Put the alias threshold inside a band, then cross in both directions.
    synth1x::ShapeTables tables;
    tables.infos={{0,2048,1000.f},{2048,2048,2000.f}};
    tables.data.resize(4096);
    bank.setShapeTables(0,std::move(tables));
    for(float hz:{1500.f,1575.f,1600.f,1550.f,1600.f,1575.f})check(0,hz);
}

TEST(OscillatorRead, DefaultVoiceAdapterAndDirectOscillatorUseTheSameReader)
{
    const auto bank=generatedBank();
    synth1x::dsp::OscillatorSection adapted,direct;
    for(auto* oscillator:{&adapted,&direct})
    {
        oscillator->prepare({44100,64,2});
        oscillator->params.osc1Wave=0;oscillator->params.osc2Wave=2;
    }
    synth1x::dsp::OscillatorAudioSettings config;
    synth1x::dsp::OscillatorAudioInput input;
    input.firstFrequency=220;input.secondFrequency=330;input.pulseWidth=input.mix=.5f;
    for(int frame=0;frame<2048;++frame)
    {
        const double actual=synth1x::dsp::OscillatorAudioRenderer::process(adapted,config,input,{},0,&bank);
        EXPECT_EQ(actual,direct.processSample({
            .firstFrequency=220, .secondFrequency=330, .mix=.5f, .bank=&bank
        }));
        EXPECT_EQ(adapted.readPhaseWords(),direct.readPhaseWords());
    }
}

TEST(OscillatorRead, RingAlwaysUsesProductMixAndSuppressesFmPhaseOffsets)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    for(int shape:{0,1,2,3,4})for(float mix:{0.f,.25f,1.f})
    for(FmControl fm:{FmControl{0,false},FmControl{16384.5f,false},FmControl{0,true}})
    for(int factor:{1,2})
    {
        OscillatorSection ring;
        ring.prepare({44100,64,2});ring.params.osc1Wave=3;ring.params.osc2Wave=shape;
        Oscillator first,second;first.setSampleRate(44100);second.setSampleRate(44100);
        first.updatePhaseIncrement(220);second.updatePhaseIncrement(330);
        OscillatorAudioInput input;
        input.firstFrequency=220;input.secondFrequency=330;input.pulseWidth=.5f;
        input.mix=mix;input.ring=true;input.fm=fm;
        const bool fmSelected=fm.depth!=0 || fm.targetActive;
        std::array<float,2> frame{};
        for(int i=0;i<256;++i)
        {
            const float carrier=first.readSample(3,.5f,0,&bank);
            float modulator=second.readSample(shape,.5f,0,&bank);
            if(shape==4 && !fmSelected)modulator*=.65f;
            if(shape==1 && fmSelected)modulator*=2.f;
            const float expected=(modulator*mix)*carrier+carrier*(1.f-mix);
            EXPECT_EQ(OscillatorAudioRenderer::process(ring,{},input,{},0,&bank,
                factor==1 ? nullptr : frame.data(),factor),expected);
            first.advancePhase();if(shape!=4)second.advancePhase();
            EXPECT_EQ(ring.osc1.getPhaseFixed27(),first.getPhaseFixed27());
            EXPECT_EQ(ring.osc2.getPhaseFixed27(),second.getPhaseFixed27());
        }
    }
}

TEST(OscillatorRead, FixedSpanPreservesScalarSamplesAndPhaseIntoFm)
{
    using synth1x::dsp::OscillatorSection;
    auto bank=generatedBank();
    for(float stack:{0.f,37.5f})for(int first:{0,1,2,3})for(int second:{0,1,2,3})
    {
        OscillatorSection block,scalar;
        for(auto* osc:{&block,&scalar})
        {
            osc->prepare({48000,64,2});
            osc->params={first,second};
            osc->stackDial=stack;
            osc->resetPhase(.93f);
        }
        OscillatorSection::Input input{.firstFrequency=441,.secondFrequency=991,
            .pulseWidth=.41f,.mix=.73f,.bank=&bank};
        std::array<float,73> samples;
        ASSERT_TRUE(block.supportsFixedSpan(&bank));
        for(float width:{-1.f,10.f,333.75f,2037.f})for(int octave:{-1,0})
        for(int count:{1,7,32,73})for(float level:{0.f,.375f,0.f})
        {
            input.pulseWidthBins=width;
            input.subGain=level;
            input.subShape=second;
            input.subOctave=octave;
            block.renderFixedSpan(samples.data(),count,input);
            for(int i=0;i<count;++i)
                EXPECT_EQ(std::bit_cast<uint32_t>(samples[i]),std::bit_cast<uint32_t>(scalar.processSample(input)));
            EXPECT_EQ(block.readPhaseWords(),scalar.readPhaseWords());
            EXPECT_EQ(block.stackPhases,scalar.stackPhases);
            EXPECT_EQ(block.subSharedPhase,scalar.subSharedPhase);
        }
        input.fmDepth=1048576.25f;
        input.correctFmPhase=true;
        EXPECT_EQ(block.processSample(input),scalar.processSample(input));
        EXPECT_FALSE(block.supportsFixedSpan(&bank));
        EXPECT_EQ(block.readPhaseWords(),scalar.readPhaseWords());
    }
}

TEST(OscillatorRead, StackTableSelectionAtSineBandBoundaryAndWithoutNativePulse)
{
    using synth1x::dsp::OscillatorSection;
    auto bank=generatedBank();
    constexpr float boundary=440.f;
    synth1x::ShapeTables sine;
    sine.infos={{0,2048,boundary},{2048,2048,1000.f}};
    sine.data.resize(2048,0.f);
    sine.data.resize(4096,1.f);
    bank.setShapeTables(3,std::move(sine));
    synth1x::ShapeTables pulse;
    pulse.infos={{0,2048,1000.f}};
    pulse.data.resize(2048,0.5f);
    bank.setShapeTables(1,std::move(pulse));
    bank.setShapeTables(5,{});

    for(int wave:{1,3})
    for(float frequency:{std::nextafter(boundary,0.f),boundary,std::nextafter(boundary,1000.f)})
    {
        OscillatorSection span,frame;
        for(auto* oscillator:{&span,&frame})
        {
            oscillator->prepare({48000,64,2});
            oscillator->params={wave,0};
            oscillator->stackDial=64.f;
        }
        OscillatorSection::Input input{.firstFrequency=frequency,.secondFrequency=440.f,
            .pulseWidth=.5f,.bank=&bank};
        std::array<float,4> output;
        span.renderFixedSpan(output.data(),output.size(),input);
        const float expected=wave==1 ? 0.5f : frequency>boundary ? 9.f*0.3f : 0.f;
        for(float sample:output)
        {
            EXPECT_EQ(sample,expected);
            EXPECT_EQ(std::bit_cast<uint32_t>(sample),
                      std::bit_cast<uint32_t>(frame.processSample(input)));
        }
        EXPECT_EQ(span.readPhaseWords(),frame.readPhaseWords());
        EXPECT_EQ(span.stackPhases,frame.stackPhases);
    }
}

TEST(OscillatorRead, MutedTonalOscillatorKeepsSignedZeroAndPhaseThroughUnmute)
{
    using synth1x::dsp::OscillatorSection;
    auto bank=generatedBank();
    synth1x::ShapeTables first;
    first.infos.push_back({0,2048,100000});
    first.data.assign(2048,-1.f);
    first.data[0]=-0.f;
    bank.setShapeTables(0,std::move(first));
    for(bool secondOnly:{false,true})for(float stack:{0.f,37.5f})for(uint32_t slave:{0u,0x06000000u})
    for(int octave:{-1,0})for(float sub:{0.f,.75f})
    {
        OscillatorSection run,scalar;
        for(auto* osc:{&run,&scalar})
        {
            osc->prepare({48000,64,2});
            osc->params={secondOnly ? 1 : 0,secondOnly ? 0 : 1};
            osc->stackDial=stack;
            (secondOnly ? osc->osc1 : osc->osc2).setPhaseFixed27(slave);
        }
        OscillatorSection::Input input{.firstFrequency=441,.secondFrequency=997,
            .subGain=sub,.subShape=2,.subOctave=octave,.bank=&bank,.pulseWidthBins=333.75f};
        std::array<float,73> samples;
        for(float mix:{secondOnly ? 1.f : 0.f,.5f,-0.f,1.f,.5f})
        {
            input.mix=mix;
            run.renderFixedSpan(samples.data(),samples.size(),input);
            for(float sample:samples)
                EXPECT_EQ(std::bit_cast<uint32_t>(sample),std::bit_cast<uint32_t>(scalar.processSample(input)));
            EXPECT_EQ(run.readPhaseWords(),scalar.readPhaseWords());
            EXPECT_EQ(run.stackPhases,scalar.stackPhases);
            EXPECT_EQ(run.subSharedPhase,scalar.subSharedPhase);
        }
    }
}

TEST(OscillatorRead, DirectAndPulseStackReadsSharePhaseRoundingAtWrap)
{
    using namespace synth1x::dsp;
    constexpr auto bits=synth1x::WaveTableBank::fineBits;
    constexpr auto density=1u<<bits;
    std::array<float,2048*density> table;
    for(size_t i=0;i<table.size();++i)table[i]=static_cast<float>(i);

    // At the last half-bin, native reads truncate while fine reads round to zero.
    constexpr auto phase=kPhaseScale27-WaveTableRead::phaseStep/(2*density);
    constexpr PulseWidthRead::Coordinate width{10,.25f};
    EXPECT_EQ(OscillatorStack::read(table.data(),phase),2047.f);
    EXPECT_EQ(OscillatorStack::readPulse(table.data(),phase,width),2047.f-9.25f);
    EXPECT_EQ(OscillatorStack::read<bits>(table.data(),phase-1),table.back());
    EXPECT_EQ(OscillatorStack::read<bits>(table.data(),phase),0.f);
    EXPECT_EQ(OscillatorStack::readPulse<bits>(table.data(),phase,width),-10.25f*density);

    // A linear ramp cannot distinguish interpolation on the two grids.
    // At the wrapped origin the offset lands halfway between fine bins 82 and 83.
    table[82]=.25f;
    table[83]=.75f;
    EXPECT_EQ(OscillatorStack::readPulse<bits>(table.data(),phase,{10,.3125f}),-.5f);
}

TEST(OscillatorRead, MutedStackPreservesZeroSignAndPhaseAcrossOversampledFrames)
{
    using synth1x::dsp::OscillatorSection;
    auto bank=generatedBank();
    synth1x::ShapeTables slave;
    slave.infos.push_back({0,2048,100000});
    slave.data.assign(2048,-.5f);
    slave.data[0]=-0.f;
    bank.setShapeTables(0,std::move(slave));
    for(int factor:{2,4,8,16})
    {
        OscillatorSection muted,reference;
        for(auto* osc:{&muted,&reference})
        {
            osc->prepare({48000,64,2});
            osc->params={3,0};
            osc->stackDial=64.f;
            osc->osc1.resetPhase(.75f);
            osc->stackPhases.fill(3u<<25);
        }
        std::array<float,16> actual{},expected{};
        OscillatorSection::Input input{.firstFrequency=440,.secondFrequency=375,.bank=&bank};
        for(int frame=0;frame<65;++frame)
        {
            input.mix=frame<64 ? 1.f : .5f;
            muted.processFrame(actual.data(),factor,input);
            input.mix=.5f;
            reference.processFrame(expected.data(),factor,input);
            if(frame==0)EXPECT_EQ(std::bit_cast<uint32_t>(actual[0]),0x80000000u);
            if(frame<64)EXPECT_EQ(actual[1],-.5f);
            else EXPECT_EQ(actual,expected);
            EXPECT_EQ(muted.readPhaseWords(),reference.readPhaseWords());
            EXPECT_EQ(muted.stackPhases,reference.stackPhases);
            EXPECT_EQ(muted.subSharedPhase,reference.subSharedPhase);
        }
    }
}

TEST(OscillatorRead, CoupledPulseRunsFollowChangingFmDepthAndSync)
{
    using namespace synth1x::dsp;
    auto bank=generatedBank();
    OscillatorSection run,scalar;
    for(auto* osc:{&run,&scalar})
    {
        osc->prepare({48000,64,2});
        osc->params={1,1};
        osc->stackDial=35.5f;
        osc->resetPhase(.97f);
    }
    std::array<FmControl,75> fm;
    std::array<float,75> output;
    for(size_t i=0;i<fm.size();++i)fm[i]={i%7==0 ? 0.f : 1048576.25f,i%3==0};
    OscillatorSection::Input input{.firstFrequency=523,.secondFrequency=220,.mix=.37f,
        .sync=true,.subGain=.7f,.subShape=3,.subOctave=-1,.bank=&bank,
        .pulseWidthBins=333.75f,.correctFmPhase=true};
    for(bool ring:{false,true,false})
    {
        input.ring=ring;
        run.renderCoupledRun(output.data(),output.size(),input,fm.data());
        for(size_t i=0;i<fm.size();++i)
        {
            input.fmDepth=fm[i].depth;
            input.fmTargetActive=fm[i].targetActive;
            EXPECT_EQ(output[i],scalar.processSample(input));
        }
        EXPECT_EQ(run.stackPhases,scalar.stackPhases);
        EXPECT_EQ(run.subSharedPhase,scalar.subSharedPhase);
        EXPECT_EQ(run.readPhaseWords(),scalar.readPhaseWords());
    }
}

TEST(OscillatorRead, CoupledRunsCanReusePitchOrPulseEnvelopeStorage)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    constexpr int count=75;
    VoiceControlBuffer glide{},envelope{},pitchLfo{},widthLfo{};
    VoiceSpanBuffer spans{},pitchRuns{},widthRuns{};
    FmControlBuffer fm{};
    for(int i=0;i<count;++i)
    {
        spans[i]=(i<12 ? 12 : i<38 ? 38 : i<59 ? 59 : count)-i;
        pitchRuns[i]=(i<33 ? 33 : count)-i;
        widthRuns[i]=(i<61 ? 61 : count)-i;
        envelope[i]=i<12 ? 0.f : i<59 ? -2.25f : 3.5f;
        glide[i]=i<38 ? .5f : -.75f;
        pitchLfo[i]=i<33 ? .5f : -.25f;
        widthLfo[i]=i<61 ? -3.5f : 2.5f;
        fm[i]={i%7 ? 1048576.25f : 0.f,true};
    }
    ReceiverLfoView lfos;
    lfos.available=true;
    lfos.receivers={{{true,synth1x::LfoDestination::BothOscillators},{true,synth1x::LfoDestination::PulseWidth}}};
    lfos.remaining={pitchRuns.data(),widthRuns.data()};
    lfos.values={pitchLfo.data(),widthLfo.data()};

    for(bool pitchEnvelope:{false,true})
        for(bool ring:{false,true})
        {
            OscillatorSection run,scalar;
            for(auto* osc:{&run,&scalar})
            {
                osc->prepare({48000,64,2});
                osc->params={1,1};
                osc->stackDial=35.5f;
                osc->resetPhase(.97f);
            }
            const OscillatorAudioSettings settings{.secondTracksKeyboard=true,.pitchReceiver=true,
                .pitchEnvelope=pitchEnvelope,.pulseReceiver=true,.pulseEnvelope=!pitchEnvelope,.pulseWidth=.41f,
                .subWave=3,.correctFmPhase=true};
            OscillatorAudioInput input{.firstFrequency=523.25f,.secondFrequency=220.f,
                .pulseWidth=.41f,.mix=.37f,.subGain=.7f,.sync=true,.ring=ring};
            auto output=envelope;
            OscillatorAudioRenderer::renderFixedRuns(run,settings,input,lfos,glide,0,&bank,
                output.data(),count,fm.data(),output.data(),spans.data());
            for(int i=0;i<count;++i)
            {
                input.firstPitch=input.secondPitch=pitchLfo[i];
                input.glidePitch=glide[i];
                input.envelope=envelope[i];
                input.fm=fm[i];
                const float expected=OscillatorAudioRenderer::process(scalar,settings,input,lfos,i,&bank);
                EXPECT_EQ(std::bit_cast<uint32_t>(output[i]),std::bit_cast<uint32_t>(expected));
            }
            EXPECT_EQ(run.readPhaseWords(),scalar.readPhaseWords());
            EXPECT_EQ(run.stackPhases,scalar.stackPhases);
            EXPECT_EQ(run.subSharedPhase,scalar.subSharedPhase);
        }
}

TEST(OscillatorRead, FixedNoiseRunsPreserveSyncAcrossEnvelopeChanges)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    constexpr int count=128;
    VoiceControlBuffer envelope{},glide{};
    VoiceSpanBuffer spans{};
    for(int i=0;i<count;++i)spans[i]=(i<31 ? 31 : i<71 ? 71 : count)-i;
    for(int i=0;i<count;++i)envelope[i]=i<31 ? 0.f : i<71 ? -18.25f : 23.5f;
    for(bool pitchEnvelope:{false,true})
    {
        OscillatorSection run,scalar;
        for(auto* osc:{&run,&scalar})
        {
            osc->prepare({48000,128,2});
            osc->params={1,4};
            osc->resetPhase(.97f);
        }
        const OscillatorAudioSettings settings{.pitchEnvelope=pitchEnvelope,
            .pulseEnvelope=!pitchEnvelope,.pulseWidth=.41f,.subWave=3};
        OscillatorAudioInput input{.firstFrequency=523.25f,.secondFrequency=220.f,
            .pulseWidth=.41f,.mix=.37f,.subGain=.7f,.sync=true};
        auto output=envelope;
        OscillatorAudioRenderer::renderFixedRuns(run,settings,input,{},glide,0,&bank,
            output.data(),count,nullptr,output.data(),spans.data());
        for(int i=0;i<count;++i)
        {
            input.envelope=envelope[i];
            const float expected=OscillatorAudioRenderer::process(scalar,settings,input,{},i,&bank);
            EXPECT_EQ(std::bit_cast<uint32_t>(output[i]),std::bit_cast<uint32_t>(expected));
        }
        EXPECT_EQ(run.readPhaseWords(),scalar.readPhaseWords());
        EXPECT_EQ(run.subSharedPhase,scalar.subSharedPhase);
    }
}

TEST(OscillatorRead, FixedNoiseSpansKeepDrawAndSyncHistory)
{
    using namespace synth1x::dsp;
    auto bank=generatedBank();
    OscillatorSection block,scalar;
    for(auto* osc:{&block,&scalar})
    {
        osc->prepare({48000,64,2});
        osc->params={1,4};
        osc->resetPhase(.98f);
    }
    OscillatorSection::Input input{.firstFrequency=3501,.secondFrequency=990,.pulseWidth=.31f,
        .mix=.73f,.bank=&bank,.pulseWidthBins=333.25f};
    for(bool sync:{false,true,true,false})
    {
        input.sync=sync;
        ASSERT_TRUE(block.supportsFixedSpan(&bank,sync));
        std::array<float,127> samples;
        block.renderFixedSpan(samples.data(),samples.size(),input);
        for(float sample:samples)EXPECT_EQ(sample,scalar.processSample(input));
        EXPECT_EQ(block.readPhaseWords(),scalar.readPhaseWords());
        EXPECT_EQ(block.subSharedPhase,scalar.subSharedPhase);
    }
    block.params.osc2Wave=1;
    EXPECT_FALSE(block.supportsFixedSpan(&bank,true));
}

TEST(OscillatorRead, FixedRunsSplitAtPitchWidthAndGlideChanges)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    constexpr int count=73;
    VoiceControlBuffer pitch{},width{},glide{};
    VoiceSpanBuffer spans{},pitchRuns{},widthRuns{};
    for(int i=0;i<count;++i)
    {
        spans[i]=(i<51 ? 51 : count)-i;
        pitchRuns[i]=(i<19 ? 19 : count)-i;
        widthRuns[i]=i%7==0 ? 1 : std::min(7-i%7,count-i);
        pitch[i]=i<19 ? 1.25f : -3.5f;
        width[i]=i%7==0 ? 2.5f : 7.75f;
        glide[i]=i<51 ? .5f : 1.75f;
    }
    ReceiverLfoView lfos;
    lfos.available=true;
    lfos.receivers={{{true,synth1x::LfoDestination::BothOscillators},{true,synth1x::LfoDestination::PulseWidth}}};
    lfos.remaining={pitchRuns.data(),widthRuns.data()};
    lfos.values={pitch.data(),width.data()};
    const OscillatorAudioSettings config{.secondTracksKeyboard=true,.pitchReceiver=true,
        .pulseReceiver=true,.pulseWidth=.41f};
    for(float dial:{0.f,37.5f})
    {
        OscillatorSection block,scalar;
        for(auto* osc:{&block,&scalar})
        {
            osc->prepare({48000,64,2});
            osc->params={1,1};
            osc->stackDial=dial;
            osc->resetPhase(.93f);
        }
        OscillatorAudioInput input{.firstFrequency=523.25f,.secondFrequency=991,
            .pulseWidth=.41f,.mix=.73f};
        std::array<float,count> output;
        OscillatorAudioRenderer::renderFixedRuns(block,config,input,lfos,glide,2,&bank,output.data(),count,nullptr,nullptr,spans.data());
        for(int i=0;i<count;++i)
        {
            input.firstPitch=input.secondPitch=pitch[i]+2;
            input.glidePitch=glide[i];
            EXPECT_EQ(output[i],OscillatorAudioRenderer::process(scalar,config,input,lfos,i,&bank));
        }
        EXPECT_EQ(block.readPhaseWords(),scalar.readPhaseWords());
        EXPECT_EQ(block.stackPhases,scalar.stackPhases);
        EXPECT_EQ(block.subSharedPhase,scalar.subSharedPhase);
    }
}

TEST(OscillatorRead, StackPhaseTracksPitchRateAndDetuneEdits)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    OscillatorSection section;
    OscillatorSection::Input input{.firstFrequency=440,.secondFrequency=220,.bank=&bank};
    std::array<uint32_t,8> expected{};
    for(float rate:{48000.f,44100.f})
    {
        section.prepare({rate,64,2});
        for(float base:{440.f,880.f})for(float dial:{32.f,64.f})for(float pitch:{0.f,1.25f,1.25f,-.5f})
        {
            input.firstFrequency=base;
            input.firstPitch=pitch;
            input.pitchReceiver=true;
            section.stackDial=dial;
            section.processSample(input);
            const auto frequencies=OscillatorStack::frequencies(base,dial);
            for(size_t lane=0;lane<expected.size();++lane)
            {
                const float hz=pitch==0 ? frequencies[lane] : ModulationEnvelope::pitchFrequency(frequencies[lane],pitch);
                expected[lane]+=compatiblePhaseIncrement(hz,rate);
            }
            EXPECT_EQ(section.stackPhases,expected);
        }
    }
}

TEST(OscillatorRead, SubTableSelectionFollowsBankBandShapeAndStackEdits)
{
    using synth1x::dsp::OscillatorSection;
    const auto bands=[](float low,float high) {
        synth1x::ShapeTables tables;
        tables.infos={{0,2048,300.f},{2048,2048,2000.f}};
        tables.data.resize(2048,low);
        tables.data.resize(4096,high);
        return tables;
    };
    auto bank=generatedBank();
    bank.setShapeTables(3,bands(.25f,-.5f));
    auto alternate=bank;
    alternate.setShapeTables(3,bands(.75f,-.25f));
    bank.setShapeTables(3,bands(.25f,-.5f));
    ASSERT_EQ(bank.tableRevision(),alternate.tableRevision());
    OscillatorSection running;
    running.prepare({48000,64,2});
    OscillatorSection::Input input{.firstFrequency=800,.secondFrequency=440,
        .mix=.25f,.subGain=.5f,.subShape=3,.subOctave=0,.bank=&bank};
    const auto check=[&] {
        // A newly prepared reader starts from the same oscillator history.
        auto fresh=running;
        fresh.prepare({48000,64,2});
        EXPECT_EQ(running.processSample(input),fresh.processSample(input));
    };
    check();
    input.firstFrequency=1600;check();
    input.subOctave=-1;check();
    running.stackDial=16;check();
    input.subShape=2;check();
    input.subShape=3;check();
    input.bank=&alternate;check();
    alternate.setShapeTables(3,bands(-.5f,.5f));check();
    alternate.setAliasBorderHz(100);check();
}

TEST(OscillatorRead, SubKeepsSharedPhaseAcrossMuteAndFractionalLevelEdits)
{
    const auto bank=generatedBank();
    for(int octave:{-1,0})for(float stack:{0.f,7.f})for(bool ring:{false,true})
    for(float level:{.00001f,.25f,1.f})
    {
        synth1x::dsp::OscillatorSection audible,muted;
        for(auto* oscillator:{&audible,&muted})
        {
            oscillator->prepare({44100,64,2});oscillator->params.osc1Wave=3;oscillator->params.osc2Wave=2;
            oscillator->stackDial=stack;
        }
        for(int frame=0;frame<4096;++frame)
        {
            const double a=audible.processSample({
                .firstFrequency=440, .secondFrequency=330, .mix=.25f, .fmDepth=16384.5f, .ring=ring,
                .subGain=level, .subShape=3, .subOctave=octave, .bank=&bank
            });
            const double b=muted.processSample({
                .firstFrequency=440, .secondFrequency=330, .mix=.25f, .fmDepth=16384.5f, .ring=ring,
                .subGain=frame<2048 ? 0.f : level, .subShape=3, .subOctave=octave, .bank=&bank
            });
            EXPECT_EQ(audible.subSharedPhase,muted.subSharedPhase);
            EXPECT_EQ(audible.subSharedPhase&synth1x::dsp::kPhaseMask27,audible.getOsc1Phase());
            if(frame>=2048)EXPECT_EQ(a,b);
        }
    }
}

TEST(OscillatorRead, PulseReceiverComposesSharedEnvelopeAndRemainingControlOnce)
{
    const auto bank=generatedBank();
    synth1x::dsp::OscillatorSection actual,reference;
    for(auto* oscillator:{&actual,&reference}){oscillator->prepare({44100,64,2});oscillator->params.osc1Wave=oscillator->params.osc2Wave=1;}
    synth1x::dsp::OscillatorAudioSettings config;config.pulseReceiver=config.pulseEnvelope=true;config.pulseWidth=.5f;
    synth1x::dsp::OscillatorAudioInput input;input.firstFrequency=input.secondFrequency=440;input.pulseWidth=.5f;
    input.fm.depth=1234.5;input.envelope=8.25;input.pulseControl=4.5;
    synth1x::dsp::VoiceControlBuffer control{};control.fill(16.125);
    synth1x::dsp::ReceiverLfoView view;view.available=true;view.receivers[0]={true,synth1x::LfoDestination::PulseWidth};view.values[0]=control.data();
    const double bins=synth1x::dsp::ModulationEnvelope::pulseWidthForDial(synth1x::dsp::fractionalDial(.5f),28.875);
    for(int frame=0;frame<256;++frame)
    {
        EXPECT_EQ(synth1x::dsp::OscillatorAudioRenderer::process(actual,config,input,view,frame,&bank),
            reference.processSample({
                .firstFrequency=440, .secondFrequency=440, .fmDepth=input.fm.depth, .bank=&bank,
                .pulseWidthBins=static_cast<float>(bins)
            }));
        EXPECT_EQ(actual.readPhaseWords(),reference.readPhaseWords());
    }
}

TEST(OscillatorRead, FinePulseAttackResumesBetweenBlocksAndKeepsNativeTargetsAtOneX)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    FilterEnvelope envelope;
    envelope.configure(4,64,10,0,0,true);
    envelope.noteOn();
    envelope.render(2,[](float,int){});
    const auto attack=envelope.modulationRamp();
    ASSERT_TRUE(attack.active(1));
    EXPECT_FLOAT_EQ(attack.levelAt(2),-10.f);
    const OscillatorAudioSettings settings{.pulseEnvelope=true,.pulseWidth=1.f};
    float native{};
    envelope.render(1,[&](float level,int){native=level;});
    ASSERT_EQ(native,-7.f);
    for(int factor:{1,2,4,8,16})for(bool second:{false,true})
    {
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={second ? 3 : 1,second ? 1 : 3};
        OscillatorAudioInput input{.firstFrequency=375,.secondFrequency=375,.mix=second ? 1.f : 0.f,
            .envelope=native,.pulseControl=1.f};
        std::array<float,16> samples{};
        OscillatorAudioRenderer::process(osc,settings,input,{},0,&bank,samples.data(),factor,&attack);
        // The generated saw is linear here. The inverted attack goes from -5
        // to -7.5 with one extra unit of shared pulse modulation.
        for(int step=0;step<factor;++step)
        {
            const float target=factor==1 ? native : -5.f-2.5f*(step+1)/factor;
            EXPECT_FLOAT_EQ(samples[step],-(1024.f+8.f*(target+1.f))/2048.f);
        }
    }
    envelope.configure(20,64,10,0,0);
    envelope.noteOn();
    const auto slow=envelope.modulationRamp();
    ASSERT_TRUE(slow.active(0));
    EXPECT_FLOAT_EQ(slow.levelAt(0),7.5f);
    EXPECT_FLOAT_EQ(slow.levelAt(1),8.f);
    EXPECT_FLOAT_EQ(slow.levelAt(5),10.f);
    EXPECT_FLOAT_EQ(slow.levelAt(.5),7.75f);
}

TEST(OscillatorRead, PulseDecayMapsEachCombinedControlAndLeavesOneXUnchanged)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    FilterEnvelope envelope;
    envelope.configure(4,512,64.f,0,0);
    envelope.noteOn();
    envelope.render(4,[](float,int){});
    const auto ramp=envelope.modulationRamp();
    ASSERT_FLOAT_EQ(ramp.levelAt(0),64.f);
    float held{};
    envelope.render(1,[&](float value,int){held=value;});

    // Cross the change of slope at zero, then stay inside one knot interval.
    for(float start:{-66.f,-63.75f})
    for(float dial:{48.f,48.5f})
    for(int factor:{1,2,4,8,16})
    {
        const float endpoints[]{start,start==-66.f ? -60.f : -62.25f};
        ReceiverLfoView view;
        view.pulseEndpoints=endpoints;
        const OscillatorAudioSettings settings{.pulseReceiver=true,.pulseEnvelope=true,.pulseWidth=dial/127.f};
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={1,3};
        OscillatorAudioInput input{.firstFrequency=375,.secondFrequency=375,.envelope=held};
        std::array<float,16> samples{};
        OscillatorAudioRenderer::process(osc,settings,input,view,0,&bank,samples.data(),factor,&ramp);
        for(int step=0;step<factor;++step)
        {
            const float u=(step+1.f)/factor;
            const double t=u/512.;
            const float decay=float(64.*(1.-t)*std::exp(-8.*t));
            const float value=factor==1 ? held : start*(1.f-u)+endpoints[1]*u+decay;
            const float bins=ModulationEnvelope::pulseWidthForDial(dial,value);
            EXPECT_NEAR(samples[step],-bins/2048.f,2.e-6f);
        }
    }
}

TEST(OscillatorRead, ProjectedPulseAndEnvelopeCombineWithoutChangingTheFmCarrier)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    OscillatorSection osc;
    osc.prepare({48000,64,2});
    osc.params={3,1};
    auto carrier=osc;
    const OscillatorAudioSettings settings{.pulseReceiver=true,.pulseEnvelope=true,.pulseWidth=1.f};
    FilterEnvelope envelope;
    envelope.configure(4,64,8,0,0);
    envelope.noteOn();
    const auto attack=envelope.modulationRamp();
    const float endpoints[]{-12.f,-6.f};
    ReceiverLfoView view;
    view.pulseEndpoints=endpoints;
    OscillatorAudioInput input{.firstFrequency=375,.secondFrequency=375,.mix=1.f,.envelope=2.f,
        .fm={1048576.f,true}};
    std::array<float,8> ramp{},held{};
    OscillatorAudioRenderer::process(osc,settings,input,view,0,&bank,ramp.data(),8,&attack);
    OscillatorAudioRenderer::process(carrier,settings,input,{},0,&bank,held.data(),8);
    for(int step=0;step<8;++step)
    {
        // Six units from the LFO plus two from the envelope across eight substeps.
        const float control=-12.f+step+1;
        EXPECT_FLOAT_EQ(ramp[step],-(1024.f+8.f*control)/2048.f);
    }
    EXPECT_EQ(osc.readPhaseWords(),carrier.readPhaseWords());
    EXPECT_EQ(osc.getSyncPhase(),carrier.getSyncPhase());
}

TEST(OscillatorRead, AudiblePulseAttackDoesNotRetuneTheFmCarrier)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    const OscillatorAudioSettings settings{.pulseEnvelope=true,.pulseWidth=1.f,.correctFmPhase=true};
    for(bool sync:{false,true})
    {
        OscillatorSection carrier,slave,mix;
        for(auto* osc:{&carrier,&slave,&mix})
        {
            osc->prepare({48000,64,2});
            osc->params={3,1};
            osc->resetPhase(.9f);
        }
        FilterEnvelope envelope;
        envelope.configure(8,64,64,0,0);
        envelope.noteOn();
        const auto attack=envelope.modulationRamp();
        OscillatorAudioInput input{.firstFrequency=3000,.secondFrequency=1500,.sync=sync,.fm={1048576.f,true}};
        for(int i=0;i<16;++i)
        {
            envelope.render(1,[&](float level,int){input.envelope=level;});
            std::array<float,8> first{},second{},both{};
            // The carrier is driven by the original stepped pulse, even
            // when the audible slave moves continuously during the attack.
            input.mix=0.f;
            OscillatorAudioRenderer::process(carrier,settings,input,{},i,&bank,first.data(),8);
            input.mix=1.f;
            OscillatorAudioRenderer::process(slave,settings,input,{},i,&bank,second.data(),8,&attack);
            input.mix=.5f;
            OscillatorAudioRenderer::process(mix,settings,input,{},i,&bank,both.data(),8,&attack);
            for(size_t j=0;j<both.size();++j)EXPECT_FLOAT_EQ(both[j],.5f*(first[j]+second[j]));
            EXPECT_EQ(mix.readPhaseWords(),carrier.readPhaseWords());
            EXPECT_EQ(mix.getSyncPhase(),carrier.getSyncPhase());
        }
    }
}

TEST(OscillatorRead, FractionalWidthKeepsTheSameFmDriveWhenOsc2BecomesAudible)
{
    using namespace synth1x::dsp;
    synth1x::WaveTableBank bank;
    bank.loadNative(48000.f);
    for(bool sync:{false,true})
    {
        OscillatorSection carrier,slave,mix;
        for(auto* osc:{&carrier,&slave,&mix})
        {
            osc->prepare({48000,64,2});
            osc->params={3,1};
            osc->resetPhase(.9f);
        }
        OscillatorSection::Input input{.firstFrequency=3000,.secondFrequency=1500,
            .fmDepth=1048576.f,.sync=sync,.bank=&bank,.pulseWidthBins=512.3125f,.correctFmPhase=true};
        for(int i=0;i<48;++i)
        {
            std::array<float,8> first{},second{},both{};
            input.mix=0.f;
            carrier.processFrame(first.data(),8,input);
            input.mix=1.f;
            slave.processFrame(second.data(),8,input);
            input.mix=.5f;
            mix.processFrame(both.data(),8,input);
            for(size_t j=0;j<both.size();++j)ASSERT_FLOAT_EQ(both[j],.5f*(first[j]+second[j]));
            ASSERT_EQ(mix.readPhaseWords(),carrier.readPhaseWords());
        }
    }
}

TEST(OscillatorRead, PitchAttackIntegratesMidpointFrequenciesAndHonorsSyncResets)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    synth1x::RenderControls controls;
    controls.modEnv.on=true;
    controls.modEnv.dest=0;
    const auto settings=synth1x::render::oscillatorAudio(controls,false);
    FilterEnvelope envelope;
    envelope.configure(1,128,128.f,0,0);
    envelope.noteOn();
    const auto attack=envelope.modulationRamp();
    for(int factor:{1,2,4,8,16})for(bool sync:{false,true})
    {
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        if(sync)osc.resetPhase(.9375f); // A 6 kHz master wraps halfway through this frame.
        auto held=osc;
        OscillatorAudioInput input{.firstFrequency=sync ? 6000.f : 1500.f,.secondFrequency=375,.mix=1.f,
            .sync=sync,.envelope=128.f,.fm={sync ? 0.f : 1048576.f,!sync}};
        std::array<float,16> actual{},reference{};
        OscillatorAudioRenderer::process(osc,settings,input,{},0,&bank,actual.data(),factor,&attack);

        // All midpoints land on calibrated integer pitch knots. Integrate
        // in Hz independently of the fixed-point phase correction.
        double sum=0.;
        for(int step=0;step<factor;++step)
        {
            if(!sync)EXPECT_NEAR(actual[step],2.*sum/(48000.*factor)-1.,1.e-7);
            const int control=factor==1 ? 128 : (2*step+1)*64/factor;
            sum+=375.f*pitchRatioWords[128+control];
        }
        input.secondFrequency=float(sum/factor);
        input.envelope=0.f;
        OscillatorAudioRenderer::process(held,settings,input,{},0,&bank,reference.data(),factor);
        EXPECT_EQ(osc.readPhaseWords(),held.readPhaseWords());
        EXPECT_EQ(osc.getSyncPhase(),held.getSyncPhase());
        // The reset clock owns the entire crossing frame at its mean frequency.
        if(sync || factor==1)EXPECT_EQ(actual,reference);
    }
}

TEST(OscillatorRead, FmAttackAndDecayCenterTheCalibratedDepthWithinSlewBounds)
{
    using namespace synth1x::dsp;
    auto bank=generatedBank();
    synth1x::ShapeTables constant;
    constant.infos.push_back({0,2048,100000});
    constant.data.assign(2048,.5f);
    bank.setShapeTables(2,std::move(constant));
    for(bool inverted:{false,true})for(int peak:{32,512})
    for(int factor:{1,2,4,8,16})for(int frame:{0,1})
    {
        synth1x::RenderControls controls;
        controls.modEnv.on=true;
        controls.modEnv.dest=2;
        controls.osc1FmAmount=inverted ? 1.f : 0.f;
        const auto settings=synth1x::render::oscillatorAudio(controls,false);
        FilterEnvelope envelope;
        envelope.configure(1,1,float(peak),0,0,inverted,true);
        envelope.noteOn();
        const auto ramp=envelope.modulationRamp();
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={0,2};
        constexpr float depth=1048576.f;
        OscillatorAudioInput input{.firstFrequency=375,.secondFrequency=375,.fm={depth,true}};
        std::array<float,16> samples{};
        OscillatorAudioRenderer::process(osc,settings,input,{},frame,&bank,samples.data(),factor,&ramp);

        // At either dial extreme the signed control selects an exact 1/512
        // dial coordinate. The small peak also exercises unclipped offsets.
        std::array<double,16> offsets{};
        double mean=0.;
        for(int step=0;step<factor;++step)
        {
            const int index=frame ? factor-1-step : step;
            const int level=peak*(2*index+1)/(2*factor);
            offsets[step]=fmDepthWords[127*(inverted ? 512-level : level)];
            mean+=offsets[step]/factor;
        }
        double clippedMean=0.;
        for(int step=0;step<factor;++step)
        {
            offsets[step]=std::clamp(offsets[step]-mean,-double(depth),double(depth));
            clippedMean+=offsets[step]/factor;
        }
        // A constant +0.5 source adds 1/256 cycle on average. The audible
        // correction must not move the carrier or Sync clock at the boundary.
        double phase=0.;
        for(int step=0;step<factor;++step)
        {
            EXPECT_NEAR(samples[step],2.*phase/kPhaseScale27-1.,1.e-7);
            phase+=(depth+.5*(depth+offsets[step]-clippedMean))/factor;
        }
        EXPECT_EQ(osc.getOsc1Phase(),3u<<19);
        EXPECT_EQ(osc.getSyncPhase(),osc.getOsc1Phase());
    }
}

TEST(OscillatorRead, SharedModulationPreservesCoreDetuneAndIndividualFmSlews)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    for(bool pitch:{false,true})
    {
        FilterEnvelope envelope;
        envelope.configure(4,64,128.f,0,0,false,!pitch);
        envelope.noteOn();
        const auto ramp=envelope.modulationRamp();
        const OscillatorAudioSettings settings{.secondTracksKeyboard=true,.pitchReceiver=true,
            .pitchEnvelope=pitch,.correctFmPhase=true,.fmEnvelopeDial=pitch ? -1.f : .6f};
        OscillatorAudioRenderer::ModulationFrame shared;
        for(int slot=0;slot<3;++slot)
        {
            OscillatorSection osc;
            osc.prepare({48000,64,2});
            osc.resetPhase(slot*.125f);
            auto separate=osc;
            OscillatorAudioInput input{.firstFrequency=375,.secondFrequency=375.f+10.f*slot,.mix=.5f,
                .glidePitch=2.5f*slot,.fm={slot==2 ? 16384.f : 1048576.f,true}};
            std::array<float,8> actual{},reference{};
            OscillatorAudioRenderer::process(osc,settings,input,{},0,&bank,actual.data(),8,&ramp,&shared);
            OscillatorAudioRenderer::process(separate,settings,input,{},0,&bank,reference.data(),8,&ramp);
            EXPECT_EQ(actual,reference);
            EXPECT_EQ(osc.readPhaseWords(),separate.readPhaseWords());
            EXPECT_EQ(osc.getSyncPhase(),separate.getSyncPhase());
        }
    }
}

TEST(OscillatorRead, OscillatorTwoPitchEnvelopeUsesTheCommonOneOctaveControl)
{
    for(bool receiver:{false,true})
    {
        synth1x::dsp::OscillatorSection actual,reference;
        for(auto* oscillator:{&actual,&reference})oscillator->prepare({44100,64,2});
        synth1x::dsp::OscillatorAudioSettings config;config.pitchEnvelope=true;config.pitchReceiver=receiver;
        synth1x::dsp::OscillatorAudioInput input;input.firstFrequency=220;input.secondFrequency=330;input.pulseWidth=.5f;input.envelope=128;
        for(int frame=0;frame<256;++frame)
        {
            synth1x::dsp::OscillatorAudioRenderer::process(actual,config,input,{},0,nullptr);
            reference.processSample({
                .firstFrequency=220, .secondFrequency=660
            });
            EXPECT_EQ(actual.readPhaseWords(),reference.readPhaseWords());
        }
    }
}

TEST(OscillatorRead, ScalarFrequenciesUseFixedCeilingAtEverySampleRate)
{
    const auto bank=generatedBank();
    const std::array<std::pair<float,float>,5> frequencies{{
        {21999.f,21999.f},{22000.f,22000.f},
        {std::nextafter(22000.f,INFINITY),22000.f},{34689.f,22000.f},{80000.f,22000.f}}};
    for(double rate:{32000.,44100.,48000.25,96000.})
        for(const auto& [requested,expected]:frequencies)
            for(int index:{0,1})for(bool tables:{false,true})
            {
                SCOPED_TRACE(rate);
                SCOPED_TRACE(requested);
                SCOPED_TRACE(index);
                SCOPED_TRACE(tables);
                synth1x::dsp::OscillatorSection actual,reference;
                synth1x::dsp::Oscillator phaseReference;
                phaseReference.setSampleRate(rate);phaseReference.updatePhaseIncrement(expected);
                for(auto* section:{&actual,&reference}) {
                    section->prepare({static_cast<float>(rate),64,2});section->params={0,2};
                }
                for(int frame=0;frame<128;++frame) {
                    const auto* selected=tables ? &bank : nullptr;
                    const auto sample=actual.processSample({
                        .firstFrequency=index==0 ? requested : 440.f, .secondFrequency=index==1 ? requested : 660.f,
                        .mix=.5f, .bank=selected
                    });
                    const auto match=reference.processSample({
                        .firstFrequency=index==0 ? expected : 440.f, .secondFrequency=index==1 ? expected : 660.f,
                        .mix=.5f, .bank=selected
                    });
                    ASSERT_EQ(actual.readPhaseWords()[2+index],phaseReference.getPhaseIncFixed27());
                    ASSERT_EQ(actual.readPhaseWords(),reference.readPhaseWords());
                    ASSERT_EQ(sample,match);
                }
            }
}

TEST(OscillatorRead, CeilingPrecedesFmRingSyncStackAndSubDispatch)
{
    auto bank=generatedBank();
    // Different bands make an uncapped table lookup observable even if only the
    // phase increment were capped. Inputs are self-authored, not reference PCM.
    synth1x::ShapeTables bands;
    for(float border:{22050.f,100000.f}) {
        bands.infos.push_back({bands.data.size(),2048,border});
        for(int i=0;i<2048;++i)
            bands.data.push_back(static_cast<float>(std::sin(i*2*std::acos(-1.)/2048))*(border==22050.f ? 1.f : .25f));
    }
    bank.setShapeTables(2,std::move(bands));
    for(int mode=0;mode<6;++mode) {
        SCOPED_TRACE(mode);
        synth1x::dsp::OscillatorSection actual,reference;
        for(auto* section:{&actual,&reference}) {
            section->prepare({44100,64,2});section->params={0,2};
            section->stackDial=mode==4 ? 32.f : 0.f;
        }
        const bool sync=mode==3,ring=mode==2;
        const double depth=mode>0 && mode<5 ? 1048576.25 : 0.;
        const double sub=mode==5 ? .25f : 0.f;
        for(int frame=0;frame<1024;++frame) {
            const auto a=actual.processSample({
                .firstFrequency=440, .secondFrequency=34689, .mix=.3f, .fmDepth=static_cast<float>(depth),
                .sync=sync, .ring=ring, .subGain=static_cast<float>(sub), .subShape=2, .subOctave=0, .bank=&bank,
                .correctFmPhase=true
            });
            const auto b=reference.processSample({
                .firstFrequency=440, .secondFrequency=22000, .mix=.3f, .fmDepth=static_cast<float>(depth),
                .sync=sync, .ring=ring, .subGain=static_cast<float>(sub), .subShape=2, .subOctave=0, .bank=&bank,
                .correctFmPhase=true
            });
            ASSERT_EQ(actual.readPhaseWords(),reference.readPhaseWords());ASSERT_EQ(a,b);
            ASSERT_EQ(actual.stackPhases,reference.stackPhases);ASSERT_EQ(actual.subSharedPhase,reference.subSharedPhase);
        }
    }
}

TEST(OscillatorRead, CeilingAppliesAfterPitchModulation)
{
    const auto bank=generatedBank();
    struct Input {float base;int control;float expected;};
    for(const auto input:{Input{40000,-128,20000},Input{20000,128,22000},Input{30000,0,22000}}) {
        synth1x::dsp::OscillatorSection actual,reference;
        for(auto* section:{&actual,&reference}){section->prepare({44100,64,2});section->params={0,2};}
        for(int frame=0;frame<128;++frame) {
            const auto a=actual.processSample({
                .firstFrequency=440, .secondFrequency=input.base, .mix=.5f, .bank=&bank,
                .secondPitch=static_cast<float>(input.control), .pitchReceiver=true
            });
            const auto b=reference.processSample({
                .firstFrequency=440, .secondFrequency=input.expected, .mix=.5f, .bank=&bank
            });
            ASSERT_EQ(actual.readPhaseWords(),reference.readPhaseWords());ASSERT_EQ(a,b);
        }
    }
}

TEST(OscillatorRead, TonalOscillatorsReadFineCyclesOnlyBetweenHostSamples)
{
    constexpr size_t length=2048*synth1x::WaveTableBank::fineDensity;
    std::vector<float> fine(length);
    for(size_t i=0;i<length;++i)fine[i]=1.f+static_cast<float>(i)/length;
    synth1x::ShapeTables shape;
    shape.infos={{0,2048,24000}};
    shape.data.resize(2048,0.f);
    shape.fineSamples=fine.data();
    synth1x::WaveTableBank bank;
    for(int wave:{0,1,2,3,5})bank.setShapeTables(wave,shape);
    for(int wave:{0,1,2,3})for(float mix:{0.f,1.f})
    {
        synth1x::dsp::OscillatorSection oscillator;
        oscillator.prepare({48000,64,2});
        oscillator.params={wave,wave};
        oscillator.resetPhase(0.f);
        std::array<float,4> samples{};
        oscillator.processFrame(samples.data(),4,{.firstFrequency=1500,.secondFrequency=1500,
            .mix=mix,.bank=&bank,.pulseWidthBins=512.5f});
        EXPECT_EQ(samples[0],0.f);
        for(int step=1;step<4;++step)
        {
            const float expected=wave==1 ? -.5f*512.5f/2048.f : 1.f+step/128.f;
            EXPECT_FLOAT_EQ(samples[step],expected);
        }
    }

    // Isolate the sub with an absent main waveform and unit sub level.
    for(int wave:{0,1,2,3})
    {
        synth1x::dsp::OscillatorSection oscillator;
        oscillator.prepare({48000,64,2});
        oscillator.params={-1,-1};
        std::array<float,4> samples{};
        oscillator.processFrame(samples.data(),4,{.firstFrequency=1500,.secondFrequency=1500,
            .subGain=1.f,.subShape=wave,.subOctave=-1,.bank=&bank});
        EXPECT_EQ(samples[0],0.f);
        for(int step=1;step<4;++step)
            EXPECT_FLOAT_EQ(samples[step],.5f*(1.f+step/256.f));
    }
}

TEST(OscillatorRead, FineFramesPreserveBaseTrajectoryAcrossWaveformsAndControlChanges)
{
    const auto bank=generatedBank();
    for(double rate:{44100.,48000.})for(int factor:{1,2,4,8,16})
    for(int first:{0,1,2,3})for(int second:{0,1,2,3,4})for(int mode:{0,1,2,3})
    {
        synth1x::dsp::OscillatorSection base,fine;
        for(auto* o:{&base,&fine}){o->prepare({static_cast<float>(rate),64,2});o->params={first,second};o->resetPhase(.87f);}
        for(int frame=0;frame<96;++frame)
        {
            if(frame==48){base.resetPhase(.13f);fine.resetPhase(.13f);}
            const bool sync=(mode&1)!=0,ring=(mode&2)!=0;
            const double stack=frame<32 ? 0.f : 37.5f,sub=frame<16 ? 0.f : .7f;
            base.stackDial=fine.stackDial=stack;
            const double f1=frame<64 ? 1046.5f : 35000.f,f2=frame<32 ? 2489.f : 10000.f;
            const double width=frame%2 ? .23f : .77f;
            const double depth=frame<8 ? 0 : 15400286.75;
            const synth1x::dsp::OscillatorSection::Input input {
                .firstFrequency=static_cast<float>(f1), .secondFrequency=static_cast<float>(f2),
                .pulseWidth=static_cast<float>(width), .mix=.35f,
                .fmDepth=static_cast<float>(depth), .sync=sync, .ring=ring, .subGain=static_cast<float>(sub), .subShape=2,
                .bank=&bank, .firstPitch=.1f, .secondPitch=-.2f, .pitchReceiver=true, .correctFmPhase=true
            };
            const double expected=base.processSample(input);
            std::array<float,16> actual{};
            fine.processFrame(actual.data(),factor,input);
            const bool fineTonalSync=factor>1 && sync && second!=4 &&
                (ring || depth<fine.osc1.getPhaseIncFixed27());
            const bool integratedFm=factor>1 && !sync && !ring && second!=4 && depth!=0;
            if(!fineTonalSync && !integratedFm)ASSERT_EQ(actual[0],expected);
            ASSERT_EQ(fine.readPhaseWords(),base.readPhaseWords());
            ASSERT_EQ(fine.subSharedPhase,base.subSharedPhase);
            ASSERT_EQ(fine.stackPhases,base.stackPhases);
            for(int i=0;i<factor;++i)ASSERT_TRUE(std::isfinite(actual[i]));
        }
    }
}

TEST(OscillatorRead, FineFmIntegratesASampledTriangleAndRetainsTheNativeClock)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    for(int factor:{2,4,8,16})
    {
        OscillatorSection native,fine;
        for(auto* osc:{&native,&fine})
        {
            osc->prepare({48000,64,2});
            osc->params={3,2};
        }
        OscillatorSection::Input input{.firstFrequency=3000,.secondFrequency=12000,
            .fmDepth=16777216,.bank=&bank,.correctFmPhase=true};
        // At these exact table knots the carrier advances 1/16 cycle per
        // host frame, plus 1/8 cycle times the instantaneous triangle.
        double phase=0;
        std::array<float,16> samples{};
        for(int frame=0;frame<24;++frame)
        {
            if(frame==5)input.fmDepth=0;
            if(frame==7)input.fmDepth=16777216;
            if(frame==14)
            {
                native.resetPhase(0);fine.resetPhase(0);
                phase=0;
            }
            native.processSample(input);
            fine.processFrame(samples.data(),factor,input);
            for(int step=0;step<factor;++step)
            {
                EXPECT_NEAR(samples[step],std::sin(2*std::acos(-1.)*phase),2e-6);
                const double position=(frame<14 ? frame : frame-14)%4+double(step)/factor;
                const double triangle=1-std::abs(2-position);
                phase+=(1./16+(input.fmDepth ? triangle/8 : 0))/factor;
            }
            EXPECT_EQ(fine.readPhaseWords(),native.readPhaseWords());
            EXPECT_EQ(fine.getSyncPhase(),native.getSyncPhase());
        }
    }
}

TEST(OscillatorRead, FineFmWithSyncBendsWithinTheFrameAndRejoinsTheMaster)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    for(int factor:{2,4,8,16})
    {
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={3,2};
        OscillatorSection::Input input{.firstFrequency=9000,.secondFrequency=12000,
            .fmDepth=16777216,.sync=true,.bank=&bank,.correctFmPhase=true};
        std::array<float,16> samples{};
        osc.processFrame(samples.data(),factor,input);
        // The slave rises from -1 to 0 in this frame. The integral of its
        // centered samples adds t*(t-1)/16 cycles to the native trajectory.
        for(int step=0;step<factor;++step)
        {
            const double t=double(step)/factor;
            EXPECT_NEAR(samples[step],std::sin(2*std::acos(-1.)*t*t/16),2e-6);
        }
        osc.processFrame(samples.data(),factor,input);
        EXPECT_NEAR(samples[0],std::sin(2*std::acos(-1.)/16),2e-6);
    }
}

TEST(OscillatorRead, LateFmSyncCrossingsResetInTheNextFrameUntilRebased)
{
    using synth1x::dsp::OscillatorSection;
    const auto bank=generatedBank();
    OscillatorSection osc;
    osc.prepare({48000,64,2});
    osc.params={3,3};
    osc.osc1.resetPhase(.8125f);
    const OscillatorSection::Input input{.firstFrequency=12000,.secondFrequency=6000,
        .mix=1,.fmDepth=1<<22,.sync=true,.bank=&bank,.correctFmPhase=true};
    std::array<float,8> samples{};
    // The slave starts at zero, so the first crossing is at 3/4. Its
    // audible reset is delayed until step 2 of the following frame.
    osc.processFrame(samples.data(),8,input);
    ASSERT_EQ(osc.osc2.getPhaseFixed27(),0u);
    auto rebased=osc,changed=osc,disabled=osc;
    osc.processFrame(samples.data(),8,input);
    for(int i=0;i<8;++i)
    {
        const double position=i<2 ? 8+i : i-2;
        EXPECT_NEAR(samples[i],std::sin(2*std::acos(-1.)*position/64),2e-6);
    }
    osc.processFrame(samples.data(),8,input);
    EXPECT_NEAR(samples[0],std::sin(2*std::acos(-1.)*6/64),2e-6);

    // A new phase start, a quality change, or leaving FM cancels the pending reset.
    rebased.resetFmPhase();
    rebased.processFrame(samples.data(),8,input);
    EXPECT_FLOAT_EQ(samples[0],0.f);
    changed.prepare({48000,64,2});
    changed.processFrame(samples.data(),4,input);
    EXPECT_FLOAT_EQ(samples[0],0.f);
    auto plain=input;
    plain.fmDepth=0;
    disabled.processFrame(samples.data(),8,plain);
    EXPECT_FLOAT_EQ(samples[0],0.f);
}

TEST(OscillatorRead, FineTonalSyncResetsAtTheMasterCrossingAndCarriesTheSlavePhase)
{
    const auto bank=generatedBank();
    struct Mode { bool ring; float depth; };
    for(int factor:{2,4,8,16})for(float start:{.875f,.9375f})
    for(const auto [ring,depth]:{Mode{false,0},Mode{true,0},Mode{true,16777216}})
    {
        synth1x::dsp::OscillatorSection oscillator;
        oscillator.prepare({48000,64,2});
        oscillator.params={3,3};
        oscillator.resetPhase(start);
        const synth1x::dsp::OscillatorSection::Input input{
            .firstFrequency=12000, .secondFrequency=9000, .mix=1.f, .fmDepth=depth,
            .sync=true, .ring=ring, .bank=&bank
        };
        std::array<float,16> samples{};
        for(int frame=0;frame<2;++frame)
        {
            oscillator.processFrame(samples.data(),factor,input);
            for(int i=0;i<factor;++i)
            {
                const double t=frame+static_cast<double>(i)/factor;
                // At the crossing the master reaches one cycle. The
                // slave advances from zero for the remaining elapsed time.
                const double crossing=(1.-start)*4;
                const double phase=t<crossing ? start+t*.1875 : (t-crossing)*.1875;
                const double master=std::sin(2*std::acos(-1.)*(start+t*.25));
                const double slave=std::sin(2*std::acos(-1.)*phase);
                EXPECT_NEAR(samples[i],ring ? master*slave : slave,2e-6);
            }
        }
    }
}

TEST(OscillatorRead, RingSyncKeepsTheNativeResetWithResidualFmPhase)
{
    using namespace synth1x::dsp;
    const auto bank=generatedBank();
    for(int factor:{2,4,8,16})
    {
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={3,2};
        std::array<float,16> samples{};
        // One frame of rising triangle FM leaves the physical master at
        // 1/16 cycle and the audible phase ahead by the integrated ramp.
        osc.processFrame(samples.data(),factor,{.firstFrequency=9000,.secondFrequency=12000,
            .fmDepth=16777216,.bank=&bank,.correctFmPhase=true});
        const double offset=(1.-1./factor)/16;
        const OscillatorSection::Input ring{.firstFrequency=12000,.secondFrequency=12000,
            .mix=1,.sync=true,.ring=true,.bank=&bank};
        // After four quarter-cycle steps the native slave resets to zero.
        // Its triangle starts at -1, even with the audible offset present.
        for(int i=0;i<5;++i)osc.processFrame(samples.data(),factor,ring);
        EXPECT_NEAR(samples[0],-std::sin(2*std::acos(-1.)*(1./16+offset)),2e-6);
    }
}

TEST(OscillatorRead, NegativeFmOffsetsTruncateTowardZero)
{
    auto bank=generatedBank();
    synth1x::ShapeTables ramp;
    ramp.infos.push_back({0,2048,100000});
    ramp.data.resize(2048);
    ramp.data[1]=1.f;
    bank.setShapeTables(3,std::move(ramp));
    // Hold the source constant so only signed increment rounding is visible.
    synth1x::ShapeTables negative;
    negative.infos.push_back({0,2048,100000});
    negative.data.assign(2048,-1.f);
    bank.setShapeTables(0,std::move(negative));
    for(int factor:{2,4,8,16})
    {
        synth1x::dsp::OscillatorSection oscillator;
        oscillator.prepare({48000,64,2});
        oscillator.params={3,0};
        oscillator.osc1.setPhaseFixed27(32);
        oscillator.osc2.setPhaseFixed27(0);
        // 375 Hz advances 2^20 phase units. The modulator stays at -1, giving a net advance of -17.
        std::array<float,16> samples{};
        oscillator.processFrame(samples.data(),factor,{.firstFrequency=375,.secondFrequency=440,
            .fmDepth=1048593,.bank=&bank});
        for(int i=0;i<factor;++i)
            EXPECT_EQ(samples[i],(32-17*i/factor)/65536.f);
    }
}

TEST(OscillatorRead, FineStackAndLowerSubFollowSignedLaneAdvancesAcrossWrap)
{
    using namespace synth1x::dsp;
    auto bank=generatedBank();
    synth1x::ShapeTables negative;
    negative.infos.push_back({0,2048,100000});
    negative.data.assign(2048,-1.f);
    bank.setShapeTables(2,std::move(negative));

    // At 375 Hz the master advances by -17 with this constant FM source.
    // Detuned lanes travel in both directions. Arrange for each one to land
    // exactly on a bin edge at step one, with the lower octave bit set.
    constexpr int64_t depth=(1<<20)+17;
    const auto frequencies=OscillatorStack::frequencies(375,64);
    for(int factor:{2,4,8,16})
    {
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={0,2};
        osc.stackDial=64;
        std::array<int64_t,8> delta;
        for(size_t i=0;i<delta.size();++i)
        {
            delta[i]=compatiblePhaseIncrement(frequencies[i],48000)-depth;
            osc.stackPhases[i]=0xf8000000u-static_cast<uint32_t>(delta[i]/factor);
        }
        const auto start=osc.stackPhases;
        std::array<float,16> samples{};
        osc.processFrame(samples.data(),factor,{.firstFrequency=375,.secondFrequency=440,
            .fmDepth=depth,.sync=true,.subGain=1,.subShape=0,.subOctave=-1,.bank=&bank});
        const auto saw=[](uint32_t phase) {return float((phase>>16)&2047)/1024.f-1.f;};
        for(int step=0;step<factor;++step)
        {
            const uint32_t master=static_cast<uint32_t>(-17*step/factor);
            float main=saw(master),sub=saw(master>>1);
            for(size_t i=0;i<delta.size();++i)
            {
                const auto phase=start[i]+static_cast<uint32_t>(delta[i]*step/factor);
                main+=saw(phase);
                sub+=saw(phase>>1);
            }
            EXPECT_FLOAT_EQ(samples[step],(main*.3f+sub*.3f)*.5f);
        }
        for(size_t i=0;i<delta.size();++i)
            EXPECT_EQ(osc.stackPhases[i],start[i]+static_cast<uint32_t>(delta[i]));
    }
}

TEST(OscillatorRead, FineFrameFollowsSignedFmAdvanceIncludingMoreThanHalfACycle)
{
    // Constant owned modulator tables make the signed FM advance independent
    // of feedback. Check analytic intermediate sine values, not another renderer.
    for(float source:{-1.f,1.f})for(int factor:{2,4,8,16})
    {
        auto bank=generatedBank();synth1x::ShapeTables constant;
        constant.infos.push_back({0,2048,100000});constant.data.assign(2048,source);
        bank.setShapeTables(2,std::move(constant));
        synth1x::dsp::OscillatorSection o;o.prepare({48000,64,2});o.params={3,2};
        o.osc1.setPhaseFixed27(0x07000000);o.osc2.setPhaseFixed27(0);
        std::array<float,16> values{};
        o.processFrame(values.data(),factor,{.firstFrequency=22000, .secondFrequency=1000, .fmDepth=67108864, .sync=true, .bank=&bank});
        const int64_t increment=o.osc1.getPhaseIncFixed27();
        const int64_t delta=increment+(source<0 ? -67108864 : 67108864);
        for(int i=0;i<factor;++i)
        {
            const uint32_t phase=(0x07000000u+static_cast<uint32_t>(delta*i/factor))&0x07ffffffu;
            EXPECT_NEAR(values[i],std::sin(2*std::acos(-1.)*phase/134217728.),2e-6);
        }
    }
}

TEST(OscillatorRead, FineFmTrajectorySuppressesAnAboveNyquistCarrierWithoutRetuning)
{
    auto bank=generatedBank();synth1x::ShapeTables constant;
    constant.infos.push_back({0,2048,100000});constant.data.assign(2048,1.f);
    bank.setShapeTables(2,std::move(constant));
    double reference=0;
    for(int factor:{1,2,4,8,16})
    {
        synth1x::dsp::OscillatorSection o;o.prepare({48000,64,2});o.params={3,2};
        synth1x::dsp::AudioDownsampler down;down.setFactor(factor);
        double re=0,im=0;
        for(int i=0;i<12288;++i)
        {
            std::array<float,16> samples{};
            // 12 kHz base + 20 kHz constant FM = 32 kHz. At 48 kHz it
            // folds to 16 kHz. A finer read must remove, not retune, this tone.
            o.processFrame(samples.data(),factor,{
                .firstFrequency=12000, .secondFrequency=1000,
                .fmDepth=static_cast<float>(20000.*134217728./48000.), .bank=&bank
            });
            const double value=down.process(samples);
            if(i>=4096){const double w=.5-.5*std::cos(2*std::acos(-1.)*(i-4096)/8191.);re+=w*value*std::cos(2*std::acos(-1.)*16000*i/48000.);im+=w*value*std::sin(2*std::acos(-1.)*16000*i/48000.);}
        }
        const double magnitude=std::hypot(re,im);
        if(factor==1){reference=magnitude;ASSERT_GT(reference,100);}
        else EXPECT_LT(magnitude,reference*.02);
    }
}

TEST(OscillatorRead, FloatTableInterpolationPreservesPhase)
{
    synth1x::ShapeTables table;table.infos.push_back({0,2048,100000});table.data.assign(2048,0);
    table.data[0]=1.0;table.data[1]=std::nextafter(-1.0f,0.0f);
    synth1x::WaveTableBank bank;bank.setShapeTables(3,std::move(table));
    synth1x::dsp::Oscillator oscillator;oscillator.setSampleRate(44100);oscillator.updatePhaseIncrement(220);
    oscillator.setPhaseFixed27(1u<<15);
    const auto sample=oscillator.readSample(3,.5,0,&bank);
    EXPECT_EQ(sample,0.0f);
    EXPECT_EQ(oscillator.getPhaseFixed27(),1u<<15);
}
