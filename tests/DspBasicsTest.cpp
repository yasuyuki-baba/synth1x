#include "dsp/RandomLfo.h"
#include "dsp/BiasedOverdriveKernel.h"
#include "dsp/OverdriveKernel.h"
#include "dsp/LfoClock.h"
#include "support/MidiMessages.h"
#include <gtest/gtest.h>
#include "dsp/Oscillator.h"
#include "dsp/AmplitudeEnvelope.h"
#include "dsp/FilterEnvelope.h"
#include "dsp/VoiceEnvelopeConfigurator.h"
#include "SynthVoice.h"
#include "support/PooledTestVoice.h"
#include "SynthEngine.h"
#include "dsp/VoiceTuning.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <bit>
#include <cmath>
#include <vector>

namespace
{
synth1x::WaveTableBank sineBank()
{
    synth1x::ShapeTables tables;
    tables.infos.push_back({0,2048,100000});
    for(int i=0;i<2048;++i)
        tables.data.push_back(static_cast<float>(std::sin(2*std::acos(-1.0f)*i/2048)));
    synth1x::WaveTableBank bank;
    bank.setShapeTables(3,std::move(tables));
    return bank;
}
}

#if SYNTH1X_DIODE_PAIR
TEST(FilterBehavior, UnisonPairsMatchScalarAudioAndHistory)
{
    using namespace synth1x;
    const auto bank=sineBank();
    for(int mode=0;mode<5;++mode)for(int factor:{1,2,4,8,16})
    {
        if(!dsp::Filter::supportsPairedMode(mode))continue;
        SCOPED_TRACE(mode);
        SCOPED_TRACE(factor);
        RenderControls params;
        params.osc1WaveIndex=params.osc2WaveIndex=1.f;
        params.filterType=mode;
        params.cutoffIndex=630.f;
        params.resonanceNorm=.6f;
        params.filterEnvAmount=.45f;
        params.filterSaturation=.25f;
        params.unisonVoices=3;
        params.unisonDetune=.35f;
        params.unisonPan=.75f;
        params.playMode=1;
        auto a=std::make_unique<test::VoiceStorage>();
        auto b=std::make_unique<test::VoiceStorage>();
        SynthVoice scalar(params,a->phase,a->pool),paired(params,b->phase,b->pool);
        for(auto* storage:{a.get(),b.get()})storage->pool.setAudioFactor(44100,factor);
        for(auto* voice:{&scalar,&paired})
        {
            voice->prepare(44100);
            voice->setWaveTableBank(&bank);
            voice->startNote(60,.9f,nullptr,8192);
        }
        constexpr int frames=73;
        for(int count:{3,2,1,3})
        {
            params.polyphony=count;
            std::array<float,2*frames*16> expected{},actual{};
            float* reference[]{expected.data(),expected.data()+frames*factor};
            float* candidate[]{actual.data(),actual.data()+frames*factor};
            audio::AudioBuffer<float> scalarOutput(reference,2,frames),pairedOutput(candidate,2,frames);
            scalar.setAudioOutput(factor,reference[0],reference[1]);
            paired.setAudioOutput(factor,candidate[0],candidate[1]);
            scalar.renderNextBlock(scalarOutput,0,frames);
            paired.renderPairedFilterBlock(pairedOutput,0,frames);
            ASSERT_TRUE(std::any_of(expected.begin(),expected.end(),[](float x){return x!=0.f;}));
            ASSERT_EQ(std::memcmp(actual.data(),expected.data(),2*frames*factor*sizeof(float)),0)<<count;
            for(int i=0;i<params.unisonVoices;++i)
            {
                std::array<uint32_t,22> left{},right{};
                ASSERT_TRUE(scalar.readRenderingCoreFloatWords(i,left));
                ASSERT_TRUE(paired.readRenderingCoreFloatWords(i,right));
                EXPECT_EQ(left,right);
            }
        }
    }
}

TEST(FilterBehavior, OversampledChordsMatchImmediateRendering)
{
    using namespace synth1x;
    const auto bank=sineBank();
    for(int mode=0;mode<5;++mode)for(int factor:{2,4,8,16})
    {
        if(!dsp::Filter::supportsPairedMode(mode))continue;
        SCOPED_TRACE(mode);
        SCOPED_TRACE(factor);
        const auto render=[&](bool paired) {
            RenderControls params;
            params.osc1WaveIndex=params.osc2WaveIndex=1.f;
            params.filterType=mode;
            params.cutoffIndex=630.f;
            params.filterEnvAmount=.45f;
            params.resonanceNorm=.6f;
            params.filterSaturation=.25f;
            params.unisonVoices=1;
            auto storage=std::make_unique<test::VoiceStorage>();
            storage->pool.setAudioFactor(44100,factor);
            dsp::CrtRandom random;
            auto dispatcher=std::make_unique<VoiceDispatcher>(random);
            // Without dispatcher controls, the same voices render immediately.
            if(paired)dispatcher->params=&params;
            dispatcher->arpeggiator.prepare(44100);
            constexpr int frames=256+73;
            std::vector<float> samples(2*frames*factor);
            std::array<SynthVoice*,5> voices;
            for(auto& voice:voices)
            {
                voice=new SynthVoice(params,storage->phase,storage->pool);
                dispatcher->addVoice(voice);
                voice->prepare(44100);
                voice->setWaveTableBank(&bank);
                voice->setAudioOutput(factor,samples.data(),samples.data()+frames*factor);
            }
            audio::AudioBuffer<float> output(2,frames);
            audio::MidiBuffer midi;
            // A full pair across an idle slot and an unpaired final note.
            for(int i:{0,2,3})voices[i]->startNote(55+3*i,.8f,nullptr,8192);
            dispatcher->renderRegion(output,midi,0,256);
            // A held multi-core note cannot complete the next pair.
            params.unisonVoices=2;
            voices[4]->startNote(72,.6f,nullptr,8192);
            params.unisonVoices=1;
            dispatcher->renderRegion(output,midi,256,73);
            return samples;
        };
        const auto expected=render(false),actual=render(true);
        ASSERT_TRUE(std::any_of(expected.begin(),expected.end(),[](float x){return x!=0.f;}));
        EXPECT_EQ(std::memcmp(expected.data(),actual.data(),expected.size()*sizeof(float)),0);
    }
}
#endif

TEST(OscillatorBehavior, GeneratedSineHasRequestedPitchAcrossRates)
{
    const auto bank=sineBank();
    for(float rate:{44100.f,48000.25f,96000.f}) for(float frequency:{110.f,440.f,1760.f})
    {
        SCOPED_TRACE(rate);
        SCOPED_TRACE(frequency);
        synth1x::dsp::Oscillator oscillator;
        oscillator.setSampleRate(rate); oscillator.updatePhaseIncrement(frequency);
        std::vector<float> crossings;
        float previous=0;
        for(int i=0;i<static_cast<int>(rate/2);++i)
        {
            const float value=oscillator.readSample(3,.5f,0,&bank);
            ASSERT_TRUE(std::isfinite(value));
            if(previous<0 && value>=0) crossings.push_back(i-value/(value-previous));
            previous=value; oscillator.advancePhase();
        }
        ASSERT_GT(crossings.size(),10u);
        const float measured=(crossings.size()-1)*rate/(crossings.back()-crossings.front());
        EXPECT_NEAR(measured,frequency,.02f); // Hz: interpolation/phase quantization tolerance.
    }
}

TEST(OscillatorBehavior, OctaveFrequencyDoublesPitchAndResetRestoresPhase)
{
    const auto bank=sineBank();
    synth1x::dsp::Oscillator low,high;
    low.setSampleRate(48000); high.setSampleRate(48000);
    low.updatePhaseIncrement(220); high.updatePhaseIncrement(440);
    EXPECT_NEAR(float(high.getPhaseIncFixed27())/low.getPhaseIncFixed27(),2,1e-5f);
    std::vector<float> first;
    for(int i=0;i<257;++i)
    { first.push_back(low.readSample(3,.5f,0,&bank)); low.advancePhase(); }
    ASSERT_NE(low.getPhaseFixed27(),0u);
    low.reset();
    EXPECT_EQ(low.getPhaseFixed27(),0u);
    for(float expected:first)
    { EXPECT_EQ(low.readSample(3,.5f,0,&bank),expected); low.advancePhase(); }
}

TEST(OscillatorBehavior, UnchangedPitchUsesTheNewSampleRateWithoutResettingPhase)
{
    synth1x::dsp::Oscillator oscillator;
    oscillator.setSampleRate(48000);
    oscillator.updatePhaseIncrement(440);
    oscillator.advancePhase();
    const auto phase=oscillator.getPhaseFixed27();
    const auto increment=oscillator.getPhaseIncFixed27();
    oscillator.setSampleRate(96000);
    oscillator.updatePhaseIncrement(440);
    EXPECT_EQ(oscillator.getPhaseFixed27(),phase);
    EXPECT_NEAR(oscillator.getPhaseIncFixed27()*2.0f,increment,1.0f);
    oscillator.updatePhaseIncrement(880);
    EXPECT_NEAR(oscillator.getPhaseIncFixed27(),increment,1.0f);
    oscillator.reset();
    oscillator.updatePhaseIncrement(880);
    oscillator.advancePhase();
    EXPECT_NEAR(oscillator.getPhaseFixed27(),increment,1.0f);
}

TEST(AmplitudeBehavior, AttackDecaySustainAndReleaseFollowTheirLifecycle)
{
    using Envelope=synth1x::dsp::AmplitudeEnvelope;
    Envelope envelope;
    envelope.setParameters(128,256,768,256);
    envelope.noteOn();
    bool sawAttack=false,sawDecay=false;
    for(int i=0;i<1024;++i)
    {
        const auto phase=envelope.getPhase();
        const float before=envelope.getLevel();
        float gain{}; envelope.render(&gain,1);
        ASSERT_TRUE(std::isfinite(gain));
        EXPECT_GE(envelope.getLevel(),0); EXPECT_LE(envelope.getLevel(),2048);
        if(phase==Envelope::Phase::Attack)
        { sawAttack=true; EXPECT_GE(envelope.getLevel(),before); }
        if(phase==Envelope::Phase::Decay)
        { sawDecay=true; EXPECT_LE(envelope.getLevel(),before); }
    }
    EXPECT_TRUE(sawAttack); EXPECT_TRUE(sawDecay);
    EXPECT_EQ(envelope.getPhase(),Envelope::Phase::Sustain);
    EXPECT_EQ(envelope.getLevel(),768);
    envelope.noteOff();
    EXPECT_EQ(envelope.getPhase(),Envelope::Phase::Release);
    for(int i=0;i<1024;++i)
    {
        const float before=envelope.getLevel();
        float gain{}; envelope.render(&gain,1);
        EXPECT_LE(envelope.getLevel(),before);
        ASSERT_TRUE(std::isfinite(gain));
    }
    EXPECT_FALSE(envelope.isActive()); EXPECT_EQ(envelope.getLevel(),0);
}

TEST(AmplitudeBehavior, ResetAndZeroDurationStagesDoNotLeaveAHeldEnvelope)
{
    synth1x::dsp::AmplitudeEnvelope envelope;
    envelope.setParameters(0,0,1024,0);
    envelope.noteOn();
    std::array<float,256> gains{};
    envelope.render(gains.data(),gains.size());
    EXPECT_EQ(envelope.getLevel(),1024);
    envelope.noteOff(); envelope.render(gains.data(),gains.size());
    EXPECT_FALSE(envelope.isActive());
    envelope.noteOn(); envelope.render(gains.data(),gains.size()); envelope.reset();
    EXPECT_FALSE(envelope.isActive()); EXPECT_EQ(envelope.getLevel(),0);
    envelope.render(gains.data(),gains.size());
    for(float gain:gains) EXPECT_EQ(gain,0);
}

TEST(FilterEnvelopeBehavior, InversionChangesSignAndSegmentsCoverRequestedFrames)
{
    using Envelope=synth1x::dsp::FilterEnvelope;
    Envelope positive,negative;
    positive.configure(128,256,1024,256,128);
    negative.configure(128,256,1024,256,128,true);
    positive.noteOn(); negative.noteOn();
    const auto levels=[](Envelope& envelope,int frames)
    {
        std::vector<int> result;
        envelope.render(frames,[&](int level,int count){
            EXPECT_GT(count,0); EXPECT_LE(std::abs(level),1024);
            result.insert(result.end(),count,level);
        });
        EXPECT_EQ(result.size(),static_cast<size_t>(frames));
        return result;
    };
    const auto a=levels(positive,512),b=levels(negative,512);
    ASSERT_EQ(a.size(),b.size());
    for(size_t i=0;i<a.size();++i) EXPECT_EQ(a[i],-b[i]);
    EXPECT_EQ(positive.getPhase(),Envelope::Phase::Sustain);
    EXPECT_EQ(positive.getLevel(),256);
    positive.noteOff(); levels(positive,512);
    EXPECT_FALSE(positive.isActive()); EXPECT_EQ(positive.getLevel(),0);
    negative.reset();
    for(int level:levels(negative,257)) EXPECT_EQ(level,0);
}

TEST(AmplitudeBehavior, ConfigurationKeepsAssignedVelocityAndRunningEnvelopeOnEdits)
{
    using namespace synth1x::dsp;
    AmplitudeEnvelope envelope;
    AmplitudeEnvelopeSettings settings{.01f,.1f,.8f,.03f,1.f,1.f};
    float reference=1;
    VoiceEnvelopeConfigurator::amplitude(envelope,reference,settings,64.f/127,44100,true);
    EXPECT_GT(reference,0);EXPECT_LT(reference,1);
    const float assigned=reference;envelope.noteOn();std::array<float,64> gains{};envelope.render(gains.data(),64);
    const auto phase=envelope.getPhase();const auto level=envelope.getLevel();const auto counter=envelope.getCounter();
    settings.sensitivity=0;settings.gain=.75f;
    VoiceEnvelopeConfigurator::amplitude(envelope,reference,settings,1,44100,false);
    EXPECT_EQ(reference,assigned);EXPECT_EQ(envelope.getPhase(),phase);
    EXPECT_EQ(envelope.getLevel(),level);EXPECT_EQ(envelope.getCounter(),counter);
    VoiceEnvelopeConfigurator::amplitude(envelope,reference,settings,1,44100,true);
    EXPECT_EQ(reference,1);
}

TEST(AmplitudeBehavior, DirectVoiceUsesPhysicalVcaAndRetiresAfterItsRelease)
{
    synth1x::RenderControls params;params.ampAttackSec=.01f;params.ampReleaseSec=.01f;
    auto voice=std::make_unique<synth1x::test::PooledTestVoice>(params);voice->prepare(44100);
    voice->startNote(60,1,nullptr,8192);
    std::array<uint32_t,16> words{};ASSERT_TRUE(voice->readRenderingCoreWords(0,words));
    EXPECT_EQ(words[6],static_cast<uint32_t>(synth1x::dsp::AmplitudeEnvelope::Phase::Attack));
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();voice->renderNextBlock(audio,0,64);
    ASSERT_TRUE(voice->readRenderingCoreWords(0,words));EXPECT_GT(words[7],0u);
    voice->stopNote(0,true);ASSERT_TRUE(voice->readRenderingCoreWords(0,words));
    EXPECT_EQ(words[6],static_cast<uint32_t>(synth1x::dsp::AmplitudeEnvelope::Phase::Release));
    const auto releaseWords=words;voice->stopNote(0,true);ASSERT_TRUE(voice->readRenderingCoreWords(0,words));
    EXPECT_EQ(words,releaseWords);
    for(int block=0;block<200;++block){audio.clear();voice->renderNextBlock(audio,0,64);}
    EXPECT_EQ(voice->getLifecyclePhase(),synth1x::dsp::VoiceLifecycle::Phase::Idle);
}

TEST(AmplitudeBehavior, FullPoolReusesAReleasingCoreBeforeStealingAHeldNote)
{
    synth1x::RenderControls params;params.polyphony=2;params.ampReleaseSec=1;
    synth1x::dsp::OscillatorPhaseRandom phase;
    auto pool=std::make_unique<synth1x::VoiceCorePool>();pool->prepare({44100,64,2},false);
    auto held=std::make_unique<synth1x::SynthVoice>(params,phase,*pool);
    auto released=std::make_unique<synth1x::SynthVoice>(params,phase,*pool);
    auto replacement=std::make_unique<synth1x::SynthVoice>(params,phase,*pool);
    for(auto* voice:{held.get(),released.get(),replacement.get()})voice->prepare(44100);
    held->startNote(60,1,nullptr,8192);released->startNote(67,1,nullptr,8192);
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();
    held->renderNextBlock(audio,0,64);released->renderNextBlock(audio,0,64);
    std::array<uint32_t,16> heldWords{},releasedWords{},nextWords{};
    ASSERT_TRUE(held->readRenderingCoreWords(0,heldWords));ASSERT_TRUE(released->readRenderingCoreWords(0,releasedWords));
    released->stopNote(0,true);replacement->startNote(72,1,nullptr,8192);
    ASSERT_TRUE(replacement->readRenderingCoreWords(0,nextWords));EXPECT_EQ(nextWords[15],releasedWords[15]);
    EXPECT_EQ(held->getLifecyclePhase(),synth1x::dsp::VoiceLifecycle::Phase::Playing);
    EXPECT_EQ(released->getLifecyclePhase(),synth1x::dsp::VoiceLifecycle::Phase::Idle);
    ASSERT_TRUE(held->readRenderingCoreWords(0,nextWords));EXPECT_EQ(nextWords[15],heldWords[15]);
}

TEST(EnvelopeBehavior, FilterEnvelopeAdvancesOnTheAssignedPhysicalCore)
{
    synth1x::RenderControls p;p.cutoffIndex=256;p.filterEnvAmount=.5f;p.filterEnv.attackSec=.01f;
    auto voice=std::make_unique<synth1x::test::PooledTestVoice>(p);voice->prepare(44100);voice->startNote(60,1,nullptr,8192);
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();voice->renderNextBlock(audio,0,64);
    std::array<uint32_t,16> words{};ASSERT_TRUE(voice->readRenderingCoreWords(0,words));
    EXPECT_GT(words[10],0u);EXPECT_GT(words[11],0u);
}

TEST(EnvelopeBehavior, OscillatorEnvelopeUsesTheResolvedPitchDials)
{
    synth1x::RenderControls on;on.modEnv.on=true;on.modEnv.dest=0;
    on.modEnv.amountDial=127;on.modEnv.attackDial=0;on.modEnv.decayDial=127;
    auto off=on;off.modEnv.on=false;
    auto a=std::make_unique<synth1x::test::PooledTestVoice>(on),b=std::make_unique<synth1x::test::PooledTestVoice>(off);
    for(auto* voice:{a.get(),b.get()}){voice->prepare(44100);voice->startNote(60,1,nullptr,8192);}
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();a->renderNextBlock(audio,0,64);b->renderNextBlock(audio,0,64);
    std::array<uint32_t,16> first{},second{};ASSERT_TRUE(a->readRenderingCoreWords(0,first));ASSERT_TRUE(b->readRenderingCoreWords(0,second));
    EXPECT_GT(first[5],second[5]*4);
}

TEST(FmBehavior, LiveStaticFmEditRetainsCurrentValueAndPhysicalCoreUntilSettled)
{
    synth1x::RenderControls controls;controls.osc1FmAmount=32.25f/127.f;
    auto voice=std::make_unique<synth1x::test::PooledTestVoice>(controls);
    voice->prepare(44100);voice->startNote(60,1,nullptr,8192);
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();voice->renderNextBlock(audio,0,64);
    std::array<uint32_t,7> initial{},edited{},settled{};
    std::array<uint32_t,16> initialCore{},editedCore{};
    ASSERT_TRUE(voice->readRenderingFmWords(0,initial));
    ASSERT_TRUE(voice->readRenderingCoreWords(0,initialCore));
    EXPECT_EQ(initial[0],initial[3]);EXPECT_EQ(initial[2],0u);

    controls.osc1FmAmount=64.25f/127.f;voice->setControllerDial(45);
    ASSERT_TRUE(voice->readRenderingFmWords(0,edited));EXPECT_EQ(edited[0],initial[0]);
    audio.clear();voice->renderNextBlock(audio,0,64);
    ASSERT_TRUE(voice->readRenderingFmWords(0,edited));
    EXPECT_EQ(edited[1],initial[0]);EXPECT_EQ(edited[5],4410u);EXPECT_GT(edited[2],0u);
    EXPECT_GT(edited[3],initial[3]);EXPECT_GE(edited[0],initial[0]);EXPECT_LT(edited[0],edited[3]);
    ASSERT_TRUE(voice->readRenderingCoreWords(0,editedCore));EXPECT_EQ(editedCore[15],initialCore[15]);

    for(int block=0;block<80;++block){audio.clear();voice->renderNextBlock(audio,0,64);}
    ASSERT_TRUE(voice->readRenderingFmWords(0,settled));
    EXPECT_EQ(settled[2],0u);EXPECT_EQ(settled[0],settled[3]);EXPECT_EQ(settled[3],edited[3]);
}

TEST(FmBehavior, SoundingRetriggerRetainsPhysicalFmSlewAndInvalidatesItsTarget)
{
    synth1x::RenderControls controls;controls.osc1FmAmount=.1f;controls.playMode=1;
    auto voice=std::make_unique<synth1x::test::PooledTestVoice>(controls);voice->prepare(44100);voice->startNote(60,1,nullptr,8192);
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();voice->renderNextBlock(audio,0,64);
    controls.osc1FmAmount=.75f;voice->setControllerDial(45);audio.clear();voice->renderNextBlock(audio,0,64);
    std::array<uint32_t,7> before{},after{};ASSERT_TRUE(voice->readRenderingFmWords(0,before));ASSERT_GT(before[2],0u);
    voice->startNote(67,1,nullptr,8192);ASSERT_TRUE(voice->readRenderingFmWords(0,after));
    for(size_t field:{0u,1u,2u,4u,5u})EXPECT_EQ(after[field],before[field]);
    EXPECT_EQ(after[3],uint32_t(-1));EXPECT_EQ(after[6],0u);
}

#include "dsp/StereoBalance.h"
#include "dsp/PanLfo.h"
TEST(StereoBalance, CenterEdgesAndOutOfRangeKeepTheNearChannelAtUnity)
{
    for(const auto values:std::array<std::array<float,3>,7>{{{-2,1,0},{-1,1,0},{-.5f,1,.5f},{0,1,1},{.5f,.5f,1},{1,0,1},{2,0,1}}})
    {
        const auto gains=synth1x::dsp::StereoBalance::gains(values[0]);
        EXPECT_EQ(gains.left,values[1]);EXPECT_EQ(gains.right,values[2]);
    }
}
TEST(StereoBalance, VoiceAndSmoothedPanUseTheSameStaticLawAtTheirOwnStages)
{
    for(float position:{-.5f,0.f,.5f})
    {
        synth1x::dsp::Amplifier voice;float voiceLeft=0,voiceRight=0;
        voice.processSample(1,1,position,voiceLeft,voiceRight);
        const float left=position==.5f ? .5f : 1.f,right=position==-.5f ? .5f : 1.f;
        EXPECT_EQ(voiceLeft,left*synth1x::dsp::OutputGain::defaultTarget);
        EXPECT_EQ(voiceRight,right*synth1x::dsp::OutputGain::defaultTarget);
        synth1x::dsp::PanLfo pan;pan.prepare(44100);float l=1,r=1;pan.process(l,r,0,position);
        EXPECT_EQ(l,left*pan.coefficient);EXPECT_EQ(r,right*pan.coefficient);
    }
}
TEST(PanInputs, BlockPanMatchesScalarStateAcrossReceiverChanges)
{
    synth1x::dsp::PanLfo block,scalar;
    block.prepare(48000);scalar.prepare(48000);
    constexpr int frames=67;
    for(int receivers:{1,3,0,2,1})
    {
        std::array<float,frames> left,right,first,second;
        const float position=static_cast<float>(receivers-2)*.25f;
        for(int i=0;i<frames;++i)
        {
            left[i]=i%7==0 ? -0.0f : static_cast<float>((i*13)%29-14)/16;
            right[i]=static_cast<float>((i*17)%31-15)/32;
            first[i]=static_cast<float>((i*7)%151-75)*.75f;
            second[i]=static_cast<float>((i*11)%181-90)*.5f;
        }
        const float* a=receivers&1 ? first.data() : nullptr;
        const float* b=receivers&2 ? second.data() : nullptr;
        auto expectedLeft=left,expectedRight=right;
        block.processBlock(left.data(),right.data(),frames,a,b,position);
        for(int i=0;i<frames;++i)
        {
            scalar.process(expectedLeft[i],expectedRight[i],(a ? a[i] : 0.f)+(b ? b[i] : 0.f),position);
            EXPECT_EQ(std::bit_cast<uint32_t>(left[i]),std::bit_cast<uint32_t>(expectedLeft[i]));
            EXPECT_EQ(std::bit_cast<uint32_t>(right[i]),std::bit_cast<uint32_t>(expectedRight[i]));
        }
        EXPECT_EQ(block.left,scalar.left);
        EXPECT_EQ(block.right,scalar.right);
    }
}

TEST(PanInputs, VoiceRetainsUnisonPlacementWithoutApplyingTheGlobalPanLfo)
{
    synth1x::RenderControls p;p.pan=.5f;p.osc1WaveIndex=1.1f;p.unisonVoices=3;p.unisonPan=.75f;
    p.lfo1.on=true;p.lfo1.dest=synth1x::LfoDestination::Pan;p.lfo1.amount=1;
    auto reference=p;reference.lfo1.on=false;reference.pan=0;
    auto actual=std::make_unique<synth1x::test::PooledTestVoice>(p),expected=std::make_unique<synth1x::test::PooledTestVoice>(reference);
    synth1x::dsp::LfoBlock lfos;lfos.controls[0].fill(64);
    for(int frame=0;frame<256;++frame)lfos.controlRemaining[0][frame]=256-frame;
    actual->setGlobalLfoBlock(&lfos);
    for(auto* voice:{actual.get(),expected.get()}){voice->prepare(44100);voice->startNote(60,1,nullptr,8192);}
    synth1x::audio::AudioBuffer<float> first(2,64),second(2,64);first.clear();second.clear();
    actual->renderNextBlock(first,0,64);expected->renderNextBlock(second,0,64);
    float energy=0;
    for(int channel=0;channel<2;++channel)for(int frame=0;frame<64;++frame)
    {EXPECT_EQ(first.getSample(channel,frame),second.getSample(channel,frame));energy+=first.getSample(channel,frame)*first.getSample(channel,frame);}
    EXPECT_GT(energy,1e-8f);
}
TEST(PanInputs, OversizeUnknownHistoryCallbacksKeepEveryChunkAndSurroundingSamples)
{
    auto engine=std::make_unique<synth1x::SynthEngine>();auto& p=engine->getParams();
    p.osc1WaveIndex=1.1f;p.lfo1.on=true;p.lfo1.dest=synth1x::LfoDestination::Pan;p.lfo1.amount=.5f;

    engine->prepareToPlay(44100,64);
    synth1x::audio::AudioBuffer<float> audio(2,1040);audio.clear();
    for(int channel=0;channel<2;++channel)for(int frame=0;frame<1040;++frame)
        if(frame<8 || frame>=1032)audio.setSample(channel,frame,7);
    synth1x::audio::MidiBuffer midi;midi.addEvent(synth1x::audio::MidiMessage::noteOn(1,60,uint8_t{100}),8);
    engine->render(audio,midi,8,1024);
    for(int chunk=0;chunk<4;++chunk)
    {
        float energy=0;
        for(int channel=0;channel<2;++channel)for(int frame=8+chunk*256;frame<8+(chunk+1)*256;++frame)
        {EXPECT_TRUE(std::isfinite(audio.getSample(channel,frame)));energy+=audio.getSample(channel,frame)*audio.getSample(channel,frame);}
        EXPECT_GT(energy,1e-8f);
    }
    for(int channel=0;channel<2;++channel)for(int frame=0;frame<1040;++frame)
        if(frame<8 || frame>=1032)EXPECT_EQ(audio.getSample(channel,frame),7);
}
TEST(StaticPanInputs, VoiceCorePlacementIsIndependentOfGlobalBalance)
{
    for(int cores:{1,3})for(float pan:{-1.f,.5f,1.f})
    {
        synth1x::RenderControls p;p.pan=pan;p.osc1WaveIndex=1.1f;p.unisonVoices=cores;p.unisonPan=.75f;
        auto centered=p;centered.pan=0;
        auto actual=std::make_unique<synth1x::test::PooledTestVoice>(p),reference=std::make_unique<synth1x::test::PooledTestVoice>(centered);
        for(auto* voice:{actual.get(),reference.get()}){voice->prepare(44100);voice->startNote(60,1,nullptr,8192);}
        synth1x::audio::AudioBuffer<float> got(2,64),expected(2,64);got.clear();expected.clear();
        actual->renderNextBlock(got,0,64);reference->renderNextBlock(expected,0,64);
        float energy=0;
        for(int channel=0;channel<2;++channel)for(int frame=0;frame<64;++frame)
        {EXPECT_EQ(got.getSample(channel,frame),expected.getSample(channel,frame));energy+=got.getSample(channel,frame)*got.getSample(channel,frame);}
        EXPECT_GT(energy,1e-8f);
    }
}

TEST(TuningBehavior, OneNoteCoarseAndFineCalculationPreservesFractionalControls)
{
    synth1x::dsp::VoiceTuningSettings config;
    config.secondTracksKeyboard=true;config.secondPitch=12;
    synth1x::dsp::VoiceTuning integral(config,69);
    const auto base=integral.prepareCore(0);
    EXPECT_EQ(base.first,440);EXPECT_EQ(base.second,880);
    config.fine=.375f;config.secondFine=.25f;
    synth1x::dsp::VoiceTuning fractional(config,69);
    const auto tuned=fractional.prepareCore(.125f);
    EXPECT_NEAR(tuned.first,440*std::pow(2.f,.5f/1200),.0001f);
    EXPECT_NEAR(tuned.second,tuned.first*std::pow(2.f,12.f/12+.25f/1200),.0002f);
    config.secondTracksKeyboard=false;
    synth1x::dsp::VoiceTuning fixedLow(config,36),fixedHigh(config,96);
    EXPECT_EQ(fixedLow.prepareCore(.125f).second,fixedHigh.prepareCore(.125f).second);
    EXPECT_NE(fixedLow.prepareCore(.125f).first,fixedHigh.prepareCore(.125f).first);
    EXPECT_NEAR(fixedLow.prepareCore(.125f).second,440*std::pow(2.f,.75f/1200),.0001f);
}

TEST(TuningBehavior, ChannelBendUsesThirtyTwoFramePartitionsAcrossCallbacks)
{
    for(int target:{8320,16383})
    {
        synth1x::SynthEngine whole,split;
        for(auto* engine:{&whole,&split}){engine->getParams().pitchBendRange=12;engine->prepareToPlay(44100,128);}
        synth1x::audio::MidiBuffer midi,empty;
        midi.addEvent(synth1x::test::pitchWheel(1,target),0);
        midi.addEvent(synth1x::audio::MidiMessage::noteOn(1,69,1.f),0);
        synth1x::audio::AudioBuffer<float> a(2,128),b(2,128);a.clear();b.clear();
        whole.render(a,midi,0,128);split.render(b,midi,0,32);
        if(target==8320)split.render(b,empty,32,96);
        else for(int start=32;start<128;start+=32)split.render(b,empty,start,32);
        for(int channel=0;channel<2;++channel)for(int i=0;i<128;++i)
            EXPECT_EQ(a.getSample(channel,i),b.getSample(channel,i));
        EXPECT_EQ(whole.pitchBendWords(1),split.pitchBendWords(1));
        EXPECT_EQ(whole.pitchBendWords(1)[0],target==8320 ? 1 : 4);
    }
}

TEST(TuningBehavior, GlideRetainsThePhysicalReceiverAcrossLegato)
{
    synth1x::RenderControls p;p.sourcePortamentoDial=64;p.portamentoAuto=true;
    auto voice=std::make_unique<synth1x::test::PooledTestVoice>(p);voice->prepare(44100);
    synth1x::audio::AudioBuffer<float> audio(2,32);audio.clear();
    voice->startNote(69,1,nullptr,8192);voice->renderNextBlock(audio,0,32);
    EXPECT_NEAR(voice->getCurrentFrequency(),440,.001f);
    voice->setNextTransition({synth1x::dsp::NoteTransitionKind::Legato,true});
    voice->startNote(81,1,nullptr,8192);audio.clear();voice->renderNextBlock(audio,0,32);
    EXPECT_NEAR(voice->getCurrentFrequency(),440,.001f); // Initial held receiver span.
    for(int i=0;i<1000;++i){audio.clear();voice->renderNextBlock(audio,0,32);}
    EXPECT_NEAR(voice->getCurrentFrequency(),880,.001f);

}

TEST(AmplitudeBehavior, AttackDurationEditsRetainProgressAndFractionalLevel)
{
    synth1x::dsp::AmplitudeEnvelope envelope;
    envelope.setParameters(100,441,496,480);envelope.noteOn();
    std::array<float,64> gain{};envelope.render(gain.data(),25);
    EXPECT_EQ(envelope.getCounter(),25);EXPECT_EQ(envelope.getLevel(),512);
    envelope.setParameters(200,441,496,480);
    EXPECT_EQ(envelope.getCounter(),50);EXPECT_EQ(envelope.getLevel(),512);
    envelope.render(gain.data(),10);
    EXPECT_EQ(envelope.getCounter(),60);
    EXPECT_DOUBLE_EQ(envelope.getLevel(),2048.0f*60/200);
    EXPECT_NE(envelope.getLevel(),std::trunc(envelope.getLevel()));
}

TEST(DspBoundaries, BiasedOverdriveStaysFiniteAtLowWetRates)
{
    for(int rate : {10000,16000,20000,20517,20518,22050})
    {
        synth1x::dsp::BiasedOverdriveKernel drive;
        drive.prepare(rate,false);
        for(int i=0;i<rate*2;++i)
            ASSERT_TRUE(std::isfinite(drive.process(.25f*std::sin(i*.13f),0))) << rate << " Hz, frame " << i;
    }
}

TEST(DspBoundaries, RandomRampClockRetainsAtLeastOneInterval)
{
    synth1x::dsp::LfoClock clock;
    clock.setSampleRate(1);
    clock.setRate(127);
    clock.advance(64);
    ASSERT_GE(clock.period,2);
    EXPECT_LT(clock.phaseIndex(),2048);
}

TEST(DspBoundaries, SlowSyncKeepsRandomRampArithmeticInRange)
{
    synth1x::dsp::LfoClock clock;
    clock.setSampleRate(384000);
    clock.setSynchronizedRate(0,0.00001f);
    clock.advance(512);
    ASSERT_GT(clock.period,100000000);
    const synth1x::dsp::RandomLfo ramp{0,127};
    const auto [value,span]=ramp.query(4,0,127,clock.period/2,clock.period,1);
    EXPECT_EQ(value,63.f);
    EXPECT_GT(span,1);
}

TEST(DspBoundaries, OverdrivePostFiltersStayFiniteAtLowRates)
{
    for(int rate : {10000,16000,22050,24000,32000})
        for(int type : {0,1,2})
            for(float tone : {110.f,127.f})
            {
                SCOPED_TRACE(::testing::Message()<<rate<<" Hz, type "<<type<<", tone "<<tone);
                synth1x::dsp::OverdriveKernel drive;
                drive.prepare(rate);
                drive.setDials(64,tone,100);
                for(int i=0;i<4096;i+=64)
                {
                    float left[64],right[64];
                    for(int j=0;j<64;++j)left[j]=right[j]=.25f*std::sin((i+j)*.13f);
                    drive.process(type,left,right,64,false);
                    for(int j=0;j<64;++j)
                        ASSERT_TRUE(std::isfinite(left[j]) && std::isfinite(right[j]));
                }
            }
}
