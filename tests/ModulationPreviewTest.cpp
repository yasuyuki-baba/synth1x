#include "editor/ModulationPreview.h"
#include "dsp/CutoffControl.h"
#include "dsp/LfoShape.h"
#include <gtest/gtest.h>

using namespace synth1x::editor;

TEST(ModulationPreview, FilterEnvelopeAndLfosStartAtTheSameBase)
{
    ModulationInput input{.cutoff=64,.filterDepth=62.5f};
    input.lfos[0]={true,3,19.5f};
    input.lfos[1]={true,3,23};
    // At dial 64 the cutoff index is 515. Query both square waves at their peak.
    const auto peak=[](float amount) {
        const synth1x::dsp::LfoShape::DepthCurve curve(synth1x::LfoDestination::Filter,amount);
        return curve.query(3,0,1024,32).first;
    };
    const float target=synth1x::dsp::CutoffControl::target(515,0,0,0,peak(19.5f),peak(23));
    const auto down=ModulationPreview(input).cutoff;
    EXPECT_FLOAT_EQ(down.envelope,-8.f/1023);
    EXPECT_FLOAT_EQ(down.lfoLow,0);
    EXPECT_FLOAT_EQ(down.lfoHigh,(target-515)/1023);
    input.filterDepth=64;
    const auto up=ModulationPreview(input).cutoff;
    EXPECT_FLOAT_EQ(up.envelope,16.f/1023);
    EXPECT_EQ(up.lfoHigh,down.lfoHigh);
    input.lfos[0].enabled=false;
    EXPECT_LT(ModulationPreview(input).cutoff.lfoHigh,up.lfoHigh);
    input.lfos[1].amount=0;
    input.filterDepth=63;
    EXPECT_EQ(ModulationPreview(input).cutoff,ModulationRange{});
}

TEST(ModulationPreview, PitchUsesBothRoutesAndHidesForNoise)
{
    ModulationInput input{.pitch=63.5f};
    input.oscillatorEnvelope={true,0,0};
    for(int destination:{0,1,2})
    {
        input.lfos[1]={true,destination,127};
        const auto range=ModulationPreview(input).pitch;
        EXPECT_FLOAT_EQ(range.envelope,-.5f);
        EXPECT_FLOAT_EQ(range.lfoLow,-.5f);
        EXPECT_FLOAT_EQ(range.lfoHigh,.5f);
    }
    input.noise=true;
    EXPECT_EQ(ModulationPreview(input).pitch,ModulationRange{});
}

TEST(ModulationPreview, FmUsesRemainingHeadroomAndRingTakesPriority)
{
    ModulationInput input{.fm=31.75f};
    input.oscillatorEnvelope={true,1,32};
    input.lfos[0]={true,6,127};
    const auto range=ModulationPreview(input).fm;
    EXPECT_FLOAT_EQ(range.envelope,-.125f);
    EXPECT_FLOAT_EQ(range.lfoLow,0);
    EXPECT_FLOAT_EQ(range.lfoHigh,.75f);
    input.oscillatorEnvelope.amount=64;
    EXPECT_EQ(ModulationPreview(input).fm.envelope,0);
    input.ring=true;
    EXPECT_EQ(ModulationPreview(input).fm,ModulationRange{});
}

TEST(ModulationPreview, PulseWidthNeedsAPulseAndStopsAtTheDialLimit)
{
    ModulationInput input{.width=63.5f};
    input.oscillatorEnvelope={true,2,127};
    input.lfos[0]={true,5,127};
    EXPECT_EQ(ModulationPreview(input).width,ModulationRange{});
    input.pulse=true;
    const auto range=ModulationPreview(input).width;
    EXPECT_FLOAT_EQ(range.envelope,.5f);
    EXPECT_NEAR(range.lfoLow,-.49f,.001f);
    EXPECT_FLOAT_EQ(range.lfoHigh,.5f);
    input.width=127;
    EXPECT_EQ(ModulationPreview(input).width.envelope,0);
    EXPECT_LT(ModulationPreview(input).width.lfoLow,0);
}

TEST(ModulationPreview, DisabledAndGainRoutesLeaveNoTraces)
{
    ModulationInput input{.cutoff=73.2f,.pitch=64,.fm=55,.width=32,.pulse=true};
    input.oscillatorEnvelope={false,2,100};
    input.lfos[0]={true,4,127};
    input.lfos[1]={true,7,127};
    const ModulationPreview preview(input);
    for(const auto& range:{preview.cutoff,preview.pitch,preview.fm,preview.width})
        EXPECT_EQ(range,ModulationRange{});
}
