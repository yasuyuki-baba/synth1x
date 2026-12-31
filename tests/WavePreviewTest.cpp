#include <gtest/gtest.h>
#include "editor/WavePreview.h"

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
