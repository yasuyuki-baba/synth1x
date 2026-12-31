#include <gtest/gtest.h>
#include "editor/EffectsPreview.h"
#include "dsp/ChorusKernel.h"
#include "dsp/Equalizer.h"
#include "dsp/Phaser.h"
#include <complex>
#include <numbers>

using namespace synth1x::editor;

TEST(EffectsPreview, PeakFollowsDisplayedFrequencyGainAndBandwidth)
{
    // Dial 63.5 sets the geometric mean of 50 Hz and 16 kHz.
    const float centre=std::log10(std::sqrt(50.f*16000.f)/20.f)/3.f;
    const EqualizerPreview flat(63.5f,64,0,64),boost(63.5f,89.4f,0,64),
        narrow(63.5f,89.4f,127,64),cut(63.5f,38.6f,0,64);
    EXPECT_NEAR(boost.decibels(centre)-flat.decibels(centre),10.f,.001f);
    EXPECT_NEAR(cut.decibels(centre)-flat.decibels(centre),-10.f,.001f);
    EXPECT_GT(boost.decibels(centre+.1f),narrow.decibels(centre+.1f));
    EXPECT_LT(EqualizerPreview(64,64,64,0).decibels(1),-39.f);
    EXPECT_LT(EqualizerPreview(64,64,64,127).decibels(0),-50.f);
}

TEST(EffectsPreview, EqualizerCurveMatchesProcessedSinesAtTheHostRate)
{
    // Tone 64 bypasses at 32 kHz and rolls off at higher rates. Also
    // cover fractional transitions and both ends of the peak frequency range.
    struct Dials {float frequency,level,q,tone;};
    constexpr Dials cases[]{
        {64,64,64,64},{64,64,64,64.5f},
        {110.5f,88.5f,78.5f,64.125f},{105.5f,20,40.5f,64.875f},
        {40,72,64,0},{127,118,90,127},{0,110,127,44.25f},{127,0,0,120.5f}
    };
    for(int rate:{32000,44100,48000,96000})
    for(const auto [frequency,level,q,tone]:cases)
    {
        const EqualizerPreview graph(frequency,level,q,tone,float(rate));
        for(double hz:{20.,100.,1000.,5000.,10000.,15000.,20000.})
        {
            if(hz>=rate/2) continue;
            SCOPED_TRACE(::testing::Message()<<"rate="<<rate<<" frequency="<<frequency<<" tone="<<tone<<" Hz="<<hz);
            synth1x::dsp::Equalizer eq;
            eq.prepare(float(rate));
            eq.setParams({level/127.f,q/127.f,tone/127.f,frequency/127.f});
            double inputPower=0.,outputPower=0.;
            for(int i=0;i<rate/2;++i)
            {
                const float input=float(.01*std::sin(2.*std::numbers::pi*hz*i/rate));
                const float output=eq.processSample(input);
                if(i<rate/4) continue;
                inputPower+=double(input)*input;
                outputPower+=double(output)*output;
            }
            const double measured=10.*std::log10(outputPower/inputPower);
            EXPECT_NEAR(graph.decibels(float(std::log10(hz/20.)/3.)),measured,.02);
        }
    }
}

TEST(EffectsPreview, DelayRepeatsRespectStereoRoutingAndFeedback)
{
    // 1/8 at 120 BPM is 250 ms. Full positive spread adds 100 ms to L.
    const auto stereo=delayPreview(0,63.5f,64,8,127);
    EXPECT_NEAR(stereo[0].left/stereo[0].right,1.4f,.001f);
    const auto fractional=delayPreview(0,63.5f,64,8.5f,127);
    EXPECT_NEAR(fractional[0].left/fractional[0].right,1.f+100.f/(14.f*500.f/24.f),.001f);
    EXPECT_FLOAT_EQ(stereo[0].level,1.f);
    EXPECT_FLOAT_EQ(stereo[2].level,.25f);
    EXPECT_FLOAT_EQ(stereo.back().left,1.f);
    const auto cross=delayPreview(1,0,64,8,1);
    EXPECT_LT(cross[0].left,cross[0].right);
    EXPECT_FLOAT_EQ(cross[1].left,cross[1].right);
    EXPECT_FLOAT_EQ(cross[1].level,0.f);
    const auto ping=delayPreview(2,127,32.5f,8,64);
    EXPECT_FLOAT_EQ(ping[0].left,.0625f);
    EXPECT_FLOAT_EQ(ping[0].right,.125f);
    EXPECT_FLOAT_EQ(ping[0].level,.5f);
    EXPECT_FLOAT_EQ(ping.back().right,1.f);
}

TEST(EffectsPreview, EffectExamplesShareOneInputAndStartFresh)
{
    const EffectWaveform dry(3,64,64,0);
    EXPECT_EQ(dry.input,dry.output);
    EXPECT_FLOAT_EQ(dry.peak,.25f);
    for(int mode=0;mode<=5;++mode)
    {
        SCOPED_TRACE(mode);
        const EffectWaveform wave(mode,64,64,64);
        EXPECT_EQ(wave.input,dry.input);
        EXPECT_NE(wave.output,dry.input);
        EXPECT_GT(wave.peak,0.f);
        for(float dial:{0.f,42.5f,127.f})
        {
            const EffectWaveform other(mode,dial,dial,dial);
            EXPECT_NE(wave.output,other.output);
            for(float sample:other.output)
                ASSERT_TRUE(std::isfinite(sample) && std::abs(sample)<=other.peak);
        }
        EXPECT_EQ(wave.output,EffectWaveform(mode,64,64,64).output);
    }
    // The Decimator holds each sample for Rate+1 frames at full mix.
    const EffectWaveform held(3,7,64,127);
    for(int i=1;i<=held.steps;++i)
        EXPECT_FLOAT_EQ(held.output[i],held.output[i-i%8]);
    EXPECT_NE(held.output[0],held.output[8]);
    // The second dial is unused on the ring modulator.
    EXPECT_EQ(EffectWaveform(4,50,0,99).output,EffectWaveform(4,50,127,99).output);
}

TEST(EffectsPreview, PhaserNotchesFollowTheStageCountAndSweep)
{
    constexpr int pairs[]{1,2,4,6};
    for(int i=0;i<4;++i)
    {
        const PhaserPreview preview(6+i,127,127,64);
        EXPECT_FLOAT_EQ(preview.rateHz,20.f);
        for(bool upper:{false,true})
        {
            // With zero feedback each odd multiple of pi cancels the dry path.
            const double f=4.*(upper ? 10000. : 100.)/48000.;
            for(int n=0;n<pairs[i];++n)
            {
                const double angle=std::numbers::pi*(2*n+1)/(4*pairs[i]);
                const double hz=48000./std::numbers::pi*std::atan(f*std::tan(angle));
                EXPECT_LT(preview.decibels(hz,upper),-80.);
            }
        }
    }
}

TEST(EffectsPreview, SlowPhaserSweepMatchesTheMeasuredImpulseResponse)
{
    // Start the sweep near the kernel's initial 200 Hz. The minimum rate
    // keeps the response nearly stationary over the impulse tail.
    const float depth=127.f*std::log10(5.f);
    constexpr int pairs[]{1,2,4,6};
    for(int i=0;i<4;++i) for(float feedback:{32.f,64.f,96.f})
    {
        const PhaserPreview preview(6+i,depth,0,feedback);
        synth1x::dsp::Phaser phaser;
        phaser.prepare(48000);
        phaser.setDials(depth,0,feedback,pairs[i]);
        std::array<float,4096> impulse{1.f};
        phaser.process(impulse.data(),nullptr,int(impulse.size()));
        for(double hz:{100.,250.,500.,1000.,3300.,6500.,14200.})
        {
            SCOPED_TRACE(::testing::Message()<<"pairs="<<pairs[i]<<" feedback="<<feedback<<" Hz="<<hz);
            std::complex<double> response{};
            for(size_t n=0;n<impulse.size();++n)
                response+=double(impulse[n])*std::polar(1.,-2.*std::numbers::pi*hz*n/48000.);
            EXPECT_NEAR(preview.decibels(hz,false),20.*std::log10(std::abs(response)),.1);
        }
    }
}

TEST(EffectsPreview, ChorusMirrorsTapPairsAndLimitsHighRateExcursions)
{
    const ChorusPreview four(4,127,127,0,0,127),fast(2,127,127,127,64,0),flat(1,64,0,64,127,64);
    EXPECT_EQ(four.voices,4);
    EXPECT_FLOAT_EQ(four.feedbackGain,-.99f);
    EXPECT_FLOAT_EQ(four.wet,1.f);
    EXPECT_FLOAT_EQ(four.rateHz,.01f);
    EXPECT_FLOAT_EQ(four.delayMs,30.f);
    EXPECT_FLOAT_EQ(four.excursionMs,30.f);
    EXPECT_FLOAT_EQ(four.tapMs(0,.25f),60.f);
    EXPECT_FLOAT_EQ(four.tapMs(2,.25f),0.f);
    EXPECT_FLOAT_EQ(four.tapMs(1,0),0.f);
    EXPECT_FLOAT_EQ(four.tapMs(3,0),60.f);
    EXPECT_FLOAT_EQ(fast.feedbackGain,0.f);
    EXPECT_FLOAT_EQ(fast.rateHz,400.f);
    EXPECT_FLOAT_EQ(fast.excursionMs,19.f/48.f);
    EXPECT_FLOAT_EQ(flat.excursionMs,0.f);
}

TEST(EffectsPreview, ChorusTapPositionsMatchARampThroughTheKernel)
{
    for(int voices:{1,2}) for(float rate:{0.f,64.25f,100.5f,127.f})
    {
        const ChorusPreview preview(voices,84.5f,105.75f,rate,64,127);
        synth1x::dsp::ChorusKernel chorus;
        ASSERT_TRUE(chorus.configure(48000,voices,84,106,64,64,127));
        chorus.setTimeDial(84.5f);
        chorus.setDepthDial(105.75f);
        chorus.setRateDial(rate);
        chorus.reset();
        // A ramp turns each tap's delay in frames into a level difference.
        std::array<float,8192> audio{};
        for(int i=0;i<4096;++i) audio[2*i]=audio[2*i+1]=i/4096.f;
        chorus.process(audio.data(),nullptr,4096);
        for(int i=3072;i<4096;i+=67) for(int channel:{0,1})
        {
            const float actual=2*i-audio[2*i+channel]*4096.f;
            const float cycles=(i+1)*preview.rateHz/48000.f;
            EXPECT_NEAR(preview.tapMs(channel,cycles)*48.f,actual,1.f);
        }
    }
}
