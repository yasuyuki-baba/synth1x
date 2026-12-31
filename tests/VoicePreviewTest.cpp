#include "editor/VoicePreview.h"
#include "dsp/Unison.h"
#include <gtest/gtest.h>

using namespace synth1x::editor;

TEST(VoicePreview, UnisonMatchesPitchAndStereoPlacementAcrossTheGroup)
{
    using synth1x::dsp::Unison;
    for(int count=1;count<=8;++count)
        for(float spread:{0.f,64.f,85.5f,127.f})
        {
            const auto preview=unisonPreview(count,58.25f,spread,36);
            const auto layout=Unison::layout(count,58.25f,36);
            ASSERT_EQ(preview.count,count);
            for(int i=0;i<count;++i)
            {
                EXPECT_NEAR(preview.pan[i],Unison::panOffset(count,i,(spread-64.f)/64.f),1e-6f);
                EXPECT_NEAR(preview.cents[i],layout.pitchCents[i],.001f);
                EXPECT_LE(std::abs(preview.cents[i]),preview.extent);
            }
        }
    const auto high=unisonPreview(127,127.f,64.f,127);
    ASSERT_EQ(high.count,8);
    EXPECT_FLOAT_EQ(high.cents[7],2450.f);
    EXPECT_FLOAT_EQ(unisonPreview(2,0.f,64.f,24).extent,50.f);
    EXPECT_FLOAT_EQ(unisonPreview(2,127.f,64.f,24).extent,50.f);
}

TEST(VoicePreview, TriadReflectsDirectionRangeAndGate)
{
    const auto up=arpeggiatorPreview(2,1,64.f);
    const auto down=arpeggiatorPreview(3,1,127.f);
    const auto both=arpeggiatorPreview(1,1,0.f);
    EXPECT_FLOAT_EQ(up.gate,64.f/127.f);
    EXPECT_FLOAT_EQ(down.gate,1.f);
    EXPECT_FLOAT_EQ(both.gate,0.f);
    constexpr int notes[]{0,4,7,12,16,19};
    for(int i=0;i<6;++i)
    {
        EXPECT_FLOAT_EQ(up.level[i],notes[i]/19.f);
        EXPECT_FLOAT_EQ(down.level[i],notes[(8-i)%6]/19.f);
        EXPECT_FLOAT_EQ(both.level[i],up.level[i]);
        EXPECT_FLOAT_EQ(both.level[10-i],up.level[i]);
    }
    const auto wide=arpeggiatorPreview(1,3,127.f);
    ASSERT_EQ(wide.count,22);
    EXPECT_FLOAT_EQ(wide.level[11],1.f);
    EXPECT_FLOAT_EQ(wide.level[21],4.f/43.f);
    const auto random=arpeggiatorPreview(4,3,64.f);
    EXPECT_EQ(random.level,arpeggiatorPreview(4,3,64.f).level);
    EXPECT_NE(random.level,arpeggiatorPreview(2,3,64.f).level);
}
