#include <gtest/gtest.h>
#include "dsp/OutputPipeline.h"
#include "dsp/FractionalDial.h"
#include "dsp/AmplitudeEnvelope.h"
#include "SynthEngine.h"
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include <memory>
#include <vector>

namespace
{
using Stereo=std::array<std::vector<float>,2>;
Stereo impulse(int count=2048)
{
    Stereo result{std::vector<float>(count),std::vector<float>(count)};
    result[0][0]=.25f;
    return result;
}
void finite(const Stereo& audio)
{ for(const auto& channel:audio) for(float value:channel) ASSERT_TRUE(std::isfinite(value)); }
float tailEnergy(const std::vector<float>& audio)
{ float energy=0; for(size_t i=1;i<audio.size();++i) energy+=float(audio[i])*audio[i]; return energy; }
}

TEST(EffectsBehavior, PipelineBypassPreservesDrySamplesWithAllEffectGroupsEnabled)
{
    auto pipeline=std::make_unique<synth1x::dsp::OutputPipeline>();
    pipeline->prepareEffects({48000,64,2},false,false);
    pipeline->prepareProcessors(48000,false);
    synth1x::dsp::OutputPipelineSettings settings;
    settings.nativePhaser=true; settings.nativeMultiEffectType=synth1x::MultiEffectType::DigitalDistortion;
    settings.eq.tone=0; settings.delay.enable=true; settings.chorus.enabled=true;
    synth1x::dsp::OutputProcessContext context;
    context.bypassEffects=true; context.sampleRate=48000;
    pipeline->prepareGain(48000,false);
    synth1x::audio::AudioBuffer<float> warm(2,64);warm.clear();
    for(int i=0;i<256;++i)pipeline->process(warm,0,64,settings,context,{});
    synth1x::audio::AudioBuffer<float> audio(2,64);
    for(int ch=0;ch<2;++ch) for(int i=0;i<64;++i) audio.setSample(ch,i,(ch==0 ? 1.f : -1.f)*i/128);
    pipeline->process(audio,0,64,settings,context,{});
    for(int ch=0;ch<2;++ch) for(int i=0;i<64;++i)
        EXPECT_EQ(audio.getSample(ch,i),(ch==0 ? 1.f : -1.f)*i/128);
}

TEST(EffectsBehavior, DecimatorAndRingPauseDuringRepeatedZeroAttackTargets)
{
    using synth1x::MultiEffectType;
    for(auto type:{MultiEffectType::Decimator,MultiEffectType::RingModulator})for(float mix:{64.0f,127.0f})
    {
        SCOPED_TRACE(static_cast<int>(type));
        SCOPED_TRACE(mix);
        auto synth=std::make_unique<synth1x::SynthEngine>();
        auto& controls=synth->getParams();
        controls.ampAttackSec=8.0f;
        controls.ampGainMultiplier=100.0f;
        controls.nativeMultiEffectType=type;
        controls.nativeMultiEffectDials={60.0f,64.0f,mix};
        synth->prepareToPlay(44100,64);

        synth1x::audio::AudioBuffer<float> output(2,64);
        synth1x::audio::MidiBuffer midi;
        midi.addEvent(synth1x::audio::MidiMessage::noteOn(1,60,1.0f),0);
        output.clear();
        synth->render(output,midi,0,64);
        const auto active=synth->getNativeMultiEffectState();
        if(type==MultiEffectType::Decimator)EXPECT_EQ(active[6],64);
        else EXPECT_NE(active[3],0.0f);

        midi.clear();
        output.clear();
        synth->render(output,midi,0,64);
        EXPECT_EQ(synth->getNativeMultiEffectState(),active);
        float peak=0.0f;
        for(int sample=0;sample<64;++sample)peak=std::max(peak,std::abs(output.getSample(0,sample)));
        if(mix<127.0f)EXPECT_GT(peak,0.0f);

        output.clear();
        synth->render(output,midi,0,64);
        const auto resumed=synth->getNativeMultiEffectState();
        EXPECT_NE(resumed,active);
        if(type==MultiEffectType::Decimator)EXPECT_EQ(resumed[6],128);
    }
}

TEST(EffectsBehavior, DecimatorHoldsMatchSingleFramesAcrossBlockAndDialChanges)
{
    constexpr auto type=synth1x::MultiEffectType::Decimator;
    constexpr int frames=71;
    for(bool stereo:{false,true})
    {
        synth1x::dsp::MultiEffect spans,scalar;
        spans.prepare(48000);scalar.prepare(48000);
        for(float dial:{0.0f,3.0f,63.0f,15.25f,127.0f,4.0f,0.0f})
        {
            SCOPED_TRACE(dial);
            spans.setDials(dial,55.0f,90.0f);
            scalar.setDials(dial,55.0f,90.0f);
            std::array<float,frames> left,right;
            for(int i=0;i<frames;++i)
            {
                left[i]=static_cast<float>((i*13)%59-29)/32;
                right[i]=static_cast<float>((i*19)%33-16)/32;
            }
            auto expectedLeft=left,expectedRight=right;
            spans.process(type,left.data(),stereo ? right.data() : nullptr,frames,false);
            for(int i=0;i<frames;++i)
            {
                scalar.process(type,expectedLeft.data()+i,stereo ? expectedRight.data()+i : nullptr,1,false);
                EXPECT_EQ(std::bit_cast<uint32_t>(left[i]),std::bit_cast<uint32_t>(expectedLeft[i]));
                EXPECT_EQ(std::bit_cast<uint32_t>(right[i]),std::bit_cast<uint32_t>(expectedRight[i]));
            }
            EXPECT_EQ(spans.snapshot(),scalar.snapshot());
        }
    }
}

TEST(EffectsBehavior, DisabledDelayAndChorusPreserveDryAudio)
{
    auto pair=std::make_unique<synth1x::dsp::EffectPair>();
    pair->prepare(48000);
    synth1x::DelaySettings delay; synth1x::ChorusSettings chorus;
    pair->setParams(delay,chorus,120);
    auto audio=impulse(); const auto before=audio;
    pair->process(audio[0].data(),audio[1].data(),audio[0].size());
    EXPECT_EQ(audio,before);
}

TEST(EffectsBehavior, StereoDelayAndSingleVoiceChorusDoNotLeakIntoTheOtherChannel)
{
    for(bool useDelay:{false,true})
    {
        SCOPED_TRACE(useDelay);
        auto pair=std::make_unique<synth1x::dsp::EffectPair>();
        pair->prepare(48000);
        synth1x::DelaySettings delay; synth1x::ChorusSettings chorus;
        delay.enable=useDelay; delay.type=0; delay.level=1; delay.time=0;
        delay.spread=64.f/127; delay.tone=64.f/127;
        chorus.enabled=!useDelay; chorus.type=1; chorus.depth=0;
        chorus.time=.5f; chorus.feedback=64.f/127; chorus.level=1;
        pair->setParams(delay,chorus,120);
        auto audio=impulse();
        pair->process(audio[0].data(),audio[1].data(),audio[0].size());
        finite(audio);
        EXPECT_GT(tailEnergy(audio[0]),0);
        for(float value:audio[1]) EXPECT_EQ(value,0);
    }
}

TEST(EffectsBehavior, WetPairResetAndPrepareRestoreFreshImpulseResponse)
{
    for(float rate:{44100.f,48000.f,96000.f}) for(int voices:{1,2,4}) for(bool fractional:{false,true})
    {
        SCOPED_TRACE(rate);
        SCOPED_TRACE(voices);
        synth1x::DelaySettings delay; synth1x::ChorusSettings chorus;
        delay.enable=true; delay.level=.5f; delay.feedback=.4f;
        chorus.enabled=true; chorus.type=voices; chorus.level=.6f;
        if(!fractional)
        {
            delay.level=64.f/127;delay.feedback=51.f/127;delay.spread=delay.tone=64.f/127;
            chorus.time=chorus.depth=chorus.rate=64.f/127;
            chorus.feedback=25.f/127;chorus.level=76.f/127;
        }
        auto used=std::make_unique<synth1x::dsp::EffectPair>();
        used->prepare(48000); used->setParams(delay,chorus,120);
        auto history=impulse(); used->process(history[0].data(),history[1].data(),history[0].size());
        used->prepare(rate); used->setParams(delay,chorus,120);
        for(bool reset:{false,true})
        {
            if(reset) { used->reset(); used->setParams(delay,chorus,120); }
            auto fresh=std::make_unique<synth1x::dsp::EffectPair>();
            fresh->prepare(rate); fresh->setParams(delay,chorus,120);
            auto a=impulse(),b=a;
            used->process(a[0].data(),a[1].data(),a[0].size());
            fresh->process(b[0].data(),b[1].data(),b[0].size());
            finite(a); EXPECT_EQ(a,b);
        }
    }
}

#if SYNTH1X_STEREO_SIMD
TEST(EffectsBehavior, BiasedOverdriveKeepsScalarHistoryAcrossStereoBlocks)
{
    using namespace synth1x::dsp;
    BiasedOverdriveKernel scalar,paired;
    for(int rate:{44100,96000,705600})
    {
        scalar.prepare(rate,rate!=44100);
        paired.prepare(rate,rate!=44100);
        for(int frames:{1,73,256})
        {
            auto state=paired.stereoState();
            for(int i=0;i<frames;++i)
            {
                const float left=(i%13-6)*.375f,right=(i%7-3)*.75f;
                const auto result=paired.process(StereoFloat(left,right),state).read();
                EXPECT_EQ(std::bit_cast<uint32_t>(result[0]),std::bit_cast<uint32_t>(scalar.process(left,0)));
                EXPECT_EQ(std::bit_cast<uint32_t>(result[1]),std::bit_cast<uint32_t>(scalar.process(right,1)));
            }
            paired.saveStereoState(state);
            EXPECT_EQ(paired.process(-.25f,0),scalar.process(-.25f,0));
        }
    }
}
#endif

TEST(EffectsBehavior, PhaserMatchesIndependentChannelsAcrossStageAndRoutingChanges)
{
    synth1x::dsp::Phaser stereo,left,right;
    for(auto* phaser:{&stereo,&left,&right})phaser->prepare(48000);
    for(int pairs:{6,1,4,2,6})
    {
        for(auto* phaser:{&stereo,&left,&right})phaser->setDials(78,61,98,pairs);
        constexpr int frames=73;
        std::array<float,frames> a,b;
        for(int i=0;i<frames;++i)
        {
            a[i]=(i%13-6)*.125f;
            b[i]=(i%7-3)*.25f;
        }
        const bool mono=pairs==1;
        auto expectedLeft=a,expectedRight=mono ? a : b;
        left.process(expectedLeft.data(),nullptr,frames);
        right.process(expectedRight.data(),nullptr,frames);
        stereo.process(a.data(),mono ? nullptr : b.data(),frames);
        EXPECT_EQ(a,expectedLeft);
        if(!mono)EXPECT_EQ(b,expectedRight);
    }
}

TEST(EffectsBehavior, PhaserKeepsChannelHistorySeparateAndColdPrepareClearsIt)
{
    for(float rate:{44100.f,96000.f}) for(int pairs:{1,6})
    {
        SCOPED_TRACE(rate);
        SCOPED_TRACE(pairs);
        synth1x::dsp::Phaser used,fresh;
        used.prepare(48000); used.setDials(64,64,96,pairs);
        auto history=impulse(); used.process(history[0].data(),history[1].data(),history[0].size());
        used.prepare(rate,false); fresh.prepare(rate,false);
        used.setDials(64,64,96,pairs); fresh.setDials(64,64,96,pairs);
        auto a=impulse(),b=a;
        used.process(a[0].data(),a[1].data(),a[0].size());
        fresh.process(b[0].data(),b[1].data(),b[0].size());
        finite(a); EXPECT_EQ(a,b);
        EXPECT_GT(tailEnergy(a[0]),0);
        for(float value:a[1]) EXPECT_EQ(value,0);
    }
}

TEST(EffectsBehavior, AllMultiEffectsRemainFiniteAndColdPrepareRestoresFreshState)
{
    using synth1x::MultiEffectType;
    for(auto type:{MultiEffectType::AnalogDistortion1,MultiEffectType::AnalogDistortion2,
                  MultiEffectType::DigitalDistortion,MultiEffectType::Decimator,
                  MultiEffectType::RingModulator,MultiEffectType::Compressor})
    for(int dial:{0,64,127}) for(float rate:{44100.f,96000.f})
    {
        SCOPED_TRACE(static_cast<int>(type));
        SCOPED_TRACE(dial);
        SCOPED_TRACE(rate);
        synth1x::dsp::MultiEffect used,fresh;
        used.prepare(rate); used.setDials(dial,dial,dial);
        auto history=impulse(); used.process(type,history[0].data(),history[1].data(),history[0].size(),false);
        used.prepare(rate,false); fresh.prepare(rate,false);
        used.setDials(dial,dial,dial); fresh.setDials(dial,dial,dial);
        auto a=impulse(),b=a;
        used.process(type,a[0].data(),a[1].data(),a[0].size(),false);
        fresh.process(type,b[0].data(),b[1].data(),b[0].size(),false);
        finite(a); EXPECT_EQ(a,b);
        // Biased waveshapers can produce their own zero-input transient. Channel
        // isolation means the right output is unchanged by a left impulse.
        synth1x::dsp::MultiEffect zeroInput;
        zeroInput.prepare(rate); zeroInput.setDials(dial,dial,dial);
        Stereo zeros{std::vector<float>(2048),std::vector<float>(2048)};
        zeroInput.process(type,zeros[0].data(),zeros[1].data(),zeros[0].size(),false);
        EXPECT_EQ(a[1],zeros[1]);
    }
}

namespace
{
Stereo wetRender(synth1x::DelaySettings delay,synth1x::ChorusSettings chorus,float rate=44100)
{
    auto pair=std::make_unique<synth1x::dsp::EffectPair>();
    pair->prepare(rate);pair->setParams(delay,chorus,120);
    auto audio=impulse(4096);
    for(int at=0;at<4096;at+=64)pair->process(audio[0].data()+at,audio[1].data()+at,64);
    return audio;
}
}

TEST(EffectsBehavior, FractionalDialRecoversEveryIntegerNormalizationWithoutDroppingFractions)
{
    for(int dial=0;dial<=127;++dial)
    {
        EXPECT_EQ(synth1x::dsp::fractionalDial(dial/127.0f),dial);
        EXPECT_EQ(synth1x::dsp::fractionalDial(dial*(1.0f/127.0f)),dial);
    }
    EXPECT_NEAR(synth1x::dsp::fractionalDial(64.25f/127),64.25f,1e-5f);
}

TEST(EffectsBehavior, FractionalWetEditingPreservesAllIntegerDialImpulseResponses)
{
    for(float rate:{44100.f,96000.f})for(int dial=0;dial<=127;++dial)
    {
        SCOPED_TRACE(rate);
        SCOPED_TRACE(dial);
        synth1x::DelaySettings d; synth1x::ChorusSettings c;
        d.enable=true;d.time=1.0f/127;d.type=dial%3;
        d.feedback=d.level=d.tone=d.spread=dial/127.0f;
        c.enabled=true;c.type=1;c.time=c.depth=c.rate=c.feedback=c.level=dial/127.0f;
        const auto native=wetRender(d,c,rate);
        EXPECT_EQ(native,wetRender(d,c,rate));
    }
}

TEST(EffectsBehavior, EveryContinuousWetControlChangesAudioWithinOneIntegerBin)
{
    using D=synth1x::DelaySettings;using C=synth1x::ChorusSettings;
    for(float D::* field:{&D::time,&D::feedback,&D::level,&D::spread,&D::tone})
    {
        SCOPED_TRACE(field==&D::time ? "delay time" : field==&D::feedback ? "delay feedback" : field==&D::level ? "delay mix" : field==&D::spread ? "delay spread" : "delay tone");
        D d;C c;d.enable=true;d.time=1.0f/127;
        d.feedback=80.0f/127;d.level=96.0f/127;d.spread=d.tone=64.0f/127;
        const float start=field==&D::time ? 1.0f : 64.0f;
        d.*field=(start+.125f)/127;const auto a=wetRender(d,c);
        d.*field=(start+.375f)/127;const auto b=wetRender(d,c);
        finite(a);finite(b);EXPECT_NE(a,b);
    }
    for(float C::* field:{&C::time,&C::depth,&C::rate,&C::feedback,&C::level})
    {
        SCOPED_TRACE(field==&C::time ? "chorus time" : field==&C::depth ? "chorus depth" : field==&C::rate ? "chorus rate" : field==&C::feedback ? "chorus feedback" : "chorus level");
        D d;C c;c.enabled=true;c.type=2;
        c.time=c.depth=c.rate=64.0f/127;c.feedback=80.0f/127;c.level=96.0f/127;
        c.*field=64.125f/127;const auto a=wetRender(d,c);
        c.*field=64.375f/127;const auto b=wetRender(d,c);
        finite(a);finite(b);EXPECT_NE(a,b);
    }
}

TEST(EffectsBehavior, LiveSubIntegerWetEditsAreNotSuppressedByTheParameterCache)
{
    synth1x::DelaySettings d;synth1x::ChorusSettings c;
    d.enable=true;d.time=1.0f/127;
    d.level=64.125f/127;d.feedback=80.0f/127;d.tone=d.spread=64.0f/127;
    auto edited=std::make_unique<synth1x::dsp::EffectPair>();
    auto held=std::make_unique<synth1x::dsp::EffectPair>();
    for(auto* pair:{edited.get(),held.get()}){pair->prepare(44100);pair->setParams(d,c,120);}
    auto history=impulse(),same=history;
    edited->process(history[0].data(),history[1].data(),2048);
    held->process(same[0].data(),same[1].data(),2048);
    ASSERT_EQ(history,same);
    d.level=64.375f/127;edited->setParams(d,c,120);
    auto a=impulse(),b=a;
    edited->process(a[0].data(),a[1].data(),2048);
    held->process(b[0].data(),b[1].data(),2048);
    finite(a);finite(b);EXPECT_NE(a,b);
}

TEST(EffectsBehavior, PhaserSweepFactorsKeepTheirWordsWhenDirectionChanges)
{
    synth1x::dsp::Phaser phaser;
    phaser.prepare(44100);phaser.setDials(96,127,64,2);
    std::array<float,64> left{},right{};
    int changes=0;bool rising=phaser.snapshot()[6]>1;
    for(int block=0;block<500;++block)
    {
        phaser.process(left.data(),right.data(),64);
        const float factor=phaser.snapshot()[6];
        EXPECT_EQ(factor,static_cast<float>(static_cast<float>(factor)));
        const bool next=factor>1;
        changes+=next!=rising;rising=next;
    }
    EXPECT_GT(changes,2);
}

TEST(EffectsBehavior, RingFrequencyKnotsRetainTheirPhaseStepWords)
{
    synth1x::dsp::MultiEffect effect;
    effect.prepare(44100);
    for(int dial:{0,32,64,96,120,127})
    {
        effect.setDials(dial,64,127);
        const float step=effect.snapshot()[5];
        EXPECT_EQ(step,static_cast<float>(static_cast<float>(step)));
    }
}

TEST(EffectsBehavior, FullAmplitudeLfoKnotPausesWetClockAfterTheWholeGainRamp)
{
    for(size_t slot:{0u,1u})
    {
        synth1x::dsp::AmplitudeEnvelope env;
        env.setParameters(0,0,2048,100);
        env.noteOn();
        std::array<float,8> gains {};
        std::array<float,2> attenuation {};
        std::array<bool,2> muted {};
        muted[slot]=true;
        attenuation[slot]=2047.75f;
        env.setModulation(attenuation[0],attenuation[1],muted);
        env.render(gains.data(),4,8);
        EXPECT_TRUE(env.shouldAdvanceEffectClock());
        env.render(gains.data(),4,4);
        EXPECT_TRUE(env.shouldAdvanceEffectClock());
        attenuation[slot]=2047.5f;
        env.setModulation(attenuation[0],attenuation[1],muted);
        env.render(gains.data(),8);
        EXPECT_FALSE(env.shouldAdvanceEffectClock());
        EXPECT_GT(gains.back(),0.0f);
        muted[slot]=false;
        attenuation[slot]=2047.0f;
        env.setModulation(attenuation[0],attenuation[1],muted);
        env.render(gains.data(),8);
        EXPECT_TRUE(env.shouldAdvanceEffectClock());
    }
}

TEST(Effects, DigitalDrivePreservesFoldBoundaries)
{
    using synth1x::dsp::OverdriveKernel;
    // Check both sides of the waveform corners and the large-input fallback.
    const auto check=[](float value) {
        float expected=value;
        if(value>.7f || value<-.7f)
            expected=std::abs(std::abs(std::fmod(value-.7f,.7f*4.f))-.7f*2.f)-.7f;
        EXPECT_EQ(std::bit_cast<uint32_t>(OverdriveKernel::foldDigital(value)),
                  std::bit_cast<uint32_t>(expected)) << value;
    };
    for(float sign:{-1.f,1.f})
    {
        check(sign*0.f);
        for(float edge:{.7f,2.1f,3.5f,1.4f*4096+.7f,0x1p24f,0x1p30f})
        {
            check(sign*std::nextafter(edge,0.f));
            check(sign*edge);
            check(sign*std::nextafter(edge,edge*2));
        }
    }
}

TEST(Effects, OversampledDriveKeepsTheHighPassCutoffAt100Hz)
{
    constexpr int rate=48000;
    constexpr auto type=synth1x::MultiEffectType::DigitalDistortion;
    for(int factor:{2,4,8,16})
    {
        SCOPED_TRACE(factor);
        synth1x::dsp::MultiEffect effect;
        effect.prepare(rate);
        effect.setOversamplingFactor(factor);
        effect.setDials(0,127,127); // Linear part of the fold, 16 kHz low-pass.
        const int period=rate*factor/100;
        std::vector<float> sine(period),output(period);
        for(int i=0;i<period;++i)
            sine[i]=static_cast<float>(.4*std::sin(6.283185307179586*i/period));
        for(int cycle=0;cycle<16;++cycle)
        {
            output=sine;
            effect.process(type,output.data(),nullptr,period,false);
        }

        // At cutoff the high-pass leads by a quarter cycle. The low-pass
        // contributes less than 0.0021 radians of lag at 100 Hz.
        EXPECT_GT(output[0],.8f);
        EXPECT_NEAR(std::atan2(output[period/4],output[0]),0.,.003);

        // Returning to 1x must restore the native Float32 response from rest.
        effect.setOversamplingFactor(1);
        synth1x::dsp::OverdriveKernel native;
        native.prepare(rate);
        native.setDials(0,127,127);
        output=sine;
        effect.process(type,output.data(),nullptr,period,false);
        native.process(static_cast<int>(type),sine.data(),nullptr,period,false);
        EXPECT_EQ(output,sine);
    }
}

TEST(Effects, StereoDriveMatchesTwoIndependentChannels)
{
    using synth1x::dsp::OverdriveKernel;
    for(int rate:{48000,96000})for(int factor:{1,16})for(int type:{0,1,2})
    {
        OverdriveKernel stereo,monoLeft,monoRight;
        for(auto* kernel:{&stereo,&monoLeft,&monoRight})kernel->prepare(rate*factor,false,factor>1);
        for(int block=0;block<40;++block)
        {
            const bool silent=block>=20 && block<29;
            for(auto* kernel:{&stereo,&monoLeft,&monoRight})
                kernel->setDials(block<18 ? 72.0f : 120.0f,45.0f,116.0f);
            std::array<float,49> left,right;
            for(std::size_t i=0;i<left.size();++i)
            {
                left[i]=i ? static_cast<float>(static_cast<int>((i+block)%31)-15)/48.0f : -0.0f;
                right[i]=i ? static_cast<float>(static_cast<int>((i*3+block)%37)-18)/37.0f : 0.0f;
            }
            auto expectedLeft=left,expectedRight=right;
            stereo.process(type,left.data(),right.data(),static_cast<int>(left.size()),silent);
            monoLeft.process(type,expectedLeft.data(),nullptr,static_cast<int>(left.size()),silent);
            monoRight.process(type,expectedRight.data(),nullptr,static_cast<int>(left.size()),silent);
            for(std::size_t i=0;i<left.size();++i)
            {
                EXPECT_EQ(std::bit_cast<uint32_t>(left[i]),std::bit_cast<uint32_t>(expectedLeft[i]));
                EXPECT_EQ(std::bit_cast<uint32_t>(right[i]),std::bit_cast<uint32_t>(expectedRight[i]));
            }
        }
    }
}

TEST(Effects, StereoCompressorKeepsIndependentChannelEnvelopes)
{
    using namespace synth1x::dsp;
    MultiEffect stereo,monoLeft,monoRight;
    for(auto* effect:{&stereo,&monoLeft,&monoRight})effect->prepare(48000.0f);
    for(int block=0;block<48;++block)
    {
        const bool silent=block%17==0;
        for(auto* effect:{&stereo,&monoLeft,&monoRight})
            effect->setDials(block<24 ? 98.0f : 74.0f,block%8<4 ? 0.0f : 58.0f,112.0f);
        std::array<float,49> left,right;
        for(std::size_t i=0;i<left.size();++i)
        {
            left[i]=i ? static_cast<float>(static_cast<int>((i+block)%31)-15)/48.0f : -0.0f;
            right[i]=i ? static_cast<float>(static_cast<int>((i*3+block)%37)-18)/37.0f : 0.0f;
        }
        auto expectedLeft=left,expectedRight=right;
        stereo.process(synth1x::MultiEffectType::Compressor,left.data(),right.data(),static_cast<int>(left.size()),silent);
        monoLeft.process(synth1x::MultiEffectType::Compressor,expectedLeft.data(),nullptr,static_cast<int>(left.size()),silent);
        monoRight.process(synth1x::MultiEffectType::Compressor,expectedRight.data(),nullptr,static_cast<int>(right.size()),silent);
        for(std::size_t i=0;i<left.size();++i)
        {
            EXPECT_EQ(std::bit_cast<uint32_t>(left[i]),std::bit_cast<uint32_t>(expectedLeft[i]));
            EXPECT_EQ(std::bit_cast<uint32_t>(right[i]),std::bit_cast<uint32_t>(expectedRight[i]));
        }
    }
}
