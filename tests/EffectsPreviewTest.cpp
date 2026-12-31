#include <gtest/gtest.h>
#include "editor/EffectsPreview.h"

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
