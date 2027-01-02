#include <gtest/gtest.h>
#include "dsp/ChorusKernel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace {
std::vector<float> render(int voices,float time,float depth,float rate,bool history=false)
{
    auto chorus=std::make_unique<synth1x::dsp::ChorusKernel>();
    EXPECT_TRUE(chorus->configure(44100,voices,64,64,64,64,127));
    if(history)
    {
        chorus->setTimeDial(23.25f);chorus->setDepthDial(78.5f);chorus->setRateDial(54.75f);
        float impulse[2]{1,-.5f};chorus->process(impulse,nullptr,1);
    }
    chorus->setTimeDial(time);chorus->setDepthDial(depth);chorus->setRateDial(rate);chorus->reset();
    std::vector<float> audio(16384);
    for(size_t i=0;i<audio.size()/2;++i)
    {
        audio[2*i]=static_cast<float>(std::sin(i*.07f));
        audio[2*i+1]=static_cast<float>(std::cos(i*.11f))*.5f;
    }
    for(int i=0;i<8192;i+=64)chorus->process(audio.data()+2*i,nullptr,64);
    return audio;
}
}

TEST(ChorusPath, ResetMakesIntegralAndFractionalEditHistoryEquivalent)
{
    for(int voices:{1,2,4})for(float dial:{64.f,64.25f})
        EXPECT_EQ(render(voices,dial,dial,dial),render(voices,dial,dial,dial,true));
}

TEST(ChorusPath, CoordinatesRemainContinuousAcrossIntegralDials)
{
    constexpr float epsilon=.00001f;
    for(int voices:{1,2,4})for(int control=0;control<3;++control)
    {
        float lower[]{64,64,64},upper[]{64,64,64};
        lower[control]-=epsilon;upper[control]+=epsilon;
        const auto exact=render(voices,64,64,64);
        for(const auto& audio:{render(voices,lower[0],lower[1],lower[2]),render(voices,upper[0],upper[1],upper[2])})
        {
            float maximum=0;
            for(size_t i=0;i<audio.size();++i)maximum=std::max(maximum,std::abs(audio[i]-exact[i]));
            EXPECT_LT(maximum,.001f)<<"voices="<<voices<<" control="<<control;
        }
    }
}

TEST(ChorusPath, ZeroDepthKeepsExactIntegralAndFractionalImpulseDelays)
{
    for(float dial:{64.f,64.125f})
    {
        auto chorus=std::make_unique<synth1x::dsp::ChorusKernel>();
        ASSERT_TRUE(chorus->configure(44100,1,64,0,64,64,127));
        chorus->setTimeDial(dial);chorus->reset();
        std::vector<float> audio(1400);audio[0]=1;
        chorus->process(audio.data(),nullptr,700);
        for(int i=1;i<700;++i)
        {
            const float expected=dial==64 ? (i==666 ? 1.f : 0.f)
                : i==667 ? .625f : i==668 ? .375f : 0.f;
            EXPECT_EQ(audio[2*i],expected);EXPECT_EQ(audio[2*i+1],0);
        }
    }
}

TEST(ChorusPath, OversampledStereoTapsFollowTheHostModulationClock)
{
    synth1x::dsp::ChorusKernel chorus;
    ASSERT_TRUE(chorus.configure(48000,2,31,127,127,64,0));
    chorus.setOversampling(true);
    chorus.reset();

    // A unit-slope send makes each wet sample equal to its source position.
    // At 400 Hz the clock completes two cycles in 240 frames. The 98-frame
    // delay has a speed-limited excursion of floor(120 / (2*pi)) = 19.
    constexpr int frames=240;
    std::array<float,2*frames> audio{},send{};
    for(int i=0;i<frames;++i)send[2*i]=send[2*i+1]=static_cast<float>(i);
    chorus.process(audio.data(),send.data(),frames);
    // Skip the initial delay and filter transient.
    constexpr double step=2.0*3.14159265358979323846/120;
    const double extent=19*.9999/std::cos(step*.5);
    for(int i=140;i<frames;++i)
    {
        // The native recurrence updates sine first, then cosine half a step ahead.
        EXPECT_NEAR(audio[2*i],i-98-extent*std::sin((i+1)*step),.005) << i;
        EXPECT_NEAR(audio[2*i+1],i-98+extent*std::cos((i+1.5)*step),.005) << i;
    }
}

TEST(ChorusPath, OversampledFourVoiceMixKeepsBothStereoPhasesAligned)
{
    synth1x::dsp::ChorusKernel chorus;
    ASSERT_TRUE(chorus.configure(48000,4,31,127,127,64,0));
    chorus.setOversampling(true);
    chorus.reset();

    // Opposite slopes distinguish left from right. The mirrored voices read
    // the same ramps with the sign of each modulation offset reversed.
    constexpr int frames=240;
    std::array<float,2*frames> audio{},send{};
    for(int i=0;i<frames;++i)
    {
        send[2*i]=static_cast<float>(i);
        send[2*i+1]=-.5f*i;
    }
    chorus.process(audio.data(),send.data(),frames);
    constexpr double step=2.0*3.14159265358979323846/120;
    const double extent=19*.9999/std::cos(step*.5);
    for(int i=140;i<frames;++i)
    {
        const double center=.5*(i-98);
        const double spread=extent*(-.8*std::sin((i+1)*step)-.2*std::cos((i+1.5)*step));
        EXPECT_NEAR(audio[2*i],center+spread,.005) << i;
        EXPECT_NEAR(audio[2*i+1],center-spread,.005) << i;
    }
}

TEST(ChorusPath, OversampledFeedbackPreservesEchoTimingAndClearsWetHistory)
{
    synth1x::dsp::ChorusKernel chorus;
    ASSERT_TRUE(chorus.configure(48000,1,31,0,64,96,127));
    chorus.setOversampling(true);
    constexpr int delay=98;
    for(bool bypass:{false,true})
    {
        std::array<float,2*240> audio{};
        audio[0]=1;
        chorus.process(audio.data(),nullptr,240);
        EXPECT_EQ(audio[0],1);
        // The wet filters spread the impulse around its original peak. The
        // second echo repeats that shape with feedback (96 - 64) * .99 / 64.
        EXPECT_GT(audio[2*delay],.9f);
        EXPECT_LT(audio[2*delay],1.f);
        for(int i=-16;i<=16;++i)
        {
            EXPECT_NEAR(audio[2*(delay+i)],audio[2*(delay-i)],1e-6f);
            EXPECT_NEAR(audio[2*(2*delay+i)],.495f*audio[2*(delay+i)],1e-6f);
        }
        if(bypass){chorus.setEnabled(false);chorus.setEnabled(true);}
        else chorus.reset();
        audio.fill(0);
        chorus.process(audio.data(),nullptr,240);
        EXPECT_TRUE(std::all_of(audio.begin(),audio.end(),[](float x){return x==0;}));
    }
}

TEST(ChorusPath, FractionalShortTapWithMaximumFeedbackDecays)
{
    synth1x::dsp::ChorusKernel chorus;
    ASSERT_TRUE(chorus.configure(32000,1,0,0,64,127,127));
    chorus.setOversampling(true);
    chorus.setTimeDial(.5f);
    chorus.reset();
    ASSERT_EQ(chorus.getDelayFramesContinuous(),1.5f);
    std::array<float,128> audio{};
    for(int block=0;block<32;++block)
    {
        audio.fill(0);
        if(block==0)audio[0]=1;
        chorus.process(audio.data(),nullptr,64);
        if(block==0)EXPECT_GT(audio[2],0.f);
        for(float value:audio)ASSERT_LE(std::abs(value),1.f);
    }
    for(float value:audio)EXPECT_LT(std::abs(value),1.e-6f);
}

TEST(ChorusPath, ShortDelaysAndLiveTimeEditsKeepTheWetHistory)
{
    synth1x::dsp::ChorusKernel chorus;
    ASSERT_TRUE(chorus.configure(48000,2,10,0,64,64,127));
    chorus.setOversampling(true);
    chorus.reset();
    // A 15-frame delay cannot accommodate two eight-frame FIR delays.
    std::array<float,128> impulse{};
    impulse[0]=1;
    chorus.process(impulse.data(),nullptr,64);
    for(int i=1;i<64;++i)EXPECT_EQ(impulse[2*i],i==15 ? 1.f : 0.f);

    // A constant signal must stay constant across ring wrap, rapid switches
    // between short and long taps, and changes of the global quality setting.
    std::array<float,128> audio{};
    auto run=[&](int frames) {
        audio.fill(.25f);
        chorus.process(audio.data(),nullptr,frames);
    };
    for(int i=0;i<32;++i)run(64);
    for(int i=0;i<1024;++i)
    {
        if(i%128==0)chorus.setOversampling(false);
        if(i%128==1)chorus.setOversampling(true);
        if(i%128!=0)chorus.setTimeDial(i%3==0 ? 10.f : 31.5f+(i%32));
        const int frames=i%3==0 ? 1 : 64;
        run(frames);
        for(int j=0;j<frames*2;++j)ASSERT_NEAR(audio[j],.5f,1.e-6f) << i;
    }
}

TEST(ChorusPath, ModulationAndAudioRingUseFloatWords)
{
    auto chorus=std::make_unique<synth1x::dsp::ChorusKernel>();
    ASSERT_TRUE(chorus->configure(44100,2,64,0,50,64,127));
    chorus->setRateDial(50.125f);
    chorus->reset();
    const float input=std::nextafter(1.0f,2.0f);
    std::array<float,128> audio{};
    audio[0]=input;
    chorus->process(audio.data(),nullptr,64);
    EXPECT_EQ(audio[0],input);
    EXPECT_EQ(audio[0],std::nextafter(1.0f,2.0f));
    EXPECT_EQ(chorus->getPhaseSin(),static_cast<float>(static_cast<float>(chorus->getPhaseSin())));
    EXPECT_EQ(chorus->getPhaseCos(),static_cast<float>(static_cast<float>(chorus->getPhaseCos())));
    for(int block=1;block<=10;++block)
    {
        audio.fill(0);chorus->process(audio.data(),nullptr,64);
        if(block==10)EXPECT_EQ(audio[2*(666-640)],input);
    }
}

TEST(ChorusPath, FractionalImpulseWeightsDoNotDependOnRingCursor)
{
    for(int voices:{1,2,4})for(int start:{0,4095,8191,16381})for(float dial:{64.1f,64.9f})
    {
        SCOPED_TRACE(::testing::Message()<<"voices="<<voices<<" start="<<start<<" dial="<<dial);
        auto chorus=std::make_unique<synth1x::dsp::ChorusKernel>();
        ASSERT_TRUE(chorus->configure(44100,voices,64,0,0,64,127));
        chorus->setTimeDial(dial);chorus->reset();
        const float delay=chorus->getDelayFramesContinuous();
        const int frames=static_cast<int>(delay);
        const float fraction=delay-frames;
        ASSERT_GT(fraction,0);ASSERT_LT(fraction,1);
        const int count=start+frames+3;
        std::vector<float> audio(2*count);
        audio[2*start]=1;audio[2*start+1]=-.5f;
        for(int at=0;at<count;at+=64)
            chorus->process(audio.data()+2*at,nullptr,std::min(64,count-at));
        const float leftGain=voices==4 ? .5f : 1.f;
        const float rightGain=voices==4 ? .5f : -.5f;
        for(int i=start+1;i<count;++i)
        {
            const float expected=i==start+frames ? 1-fraction
                : i==start+frames+1 ? fraction : 0.f;
            EXPECT_NEAR(audio[2*i],expected*leftGain,0.000001f)<<"frame="<<i;
            EXPECT_NEAR(audio[2*i+1],expected*rightGain,0.000001f)<<"frame="<<i;
        }
    }
}

TEST(ChorusPath, LongDelayDoesNotWrapAtMaximumWetRate)
{
    auto chorus=std::make_unique<synth1x::dsp::ChorusKernel>();
    ASSERT_TRUE(chorus->configure(384000,1,127,0,0,64,127));
    chorus->reset();
    const int delay=chorus->getDelayFrames();
    ASSERT_GT(delay,8192);
    for(int frame=0;frame<=delay;++frame)
    {
        float dry[2]{};
        float send[2]{frame==0 ? 1.f : 0.f,0.f};
        chorus->process(dry,send,1);
        ASSERT_NEAR(dry[0],frame==delay ? 1.f : 0.f,1e-4f) << frame;
    }
}
