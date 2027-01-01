#include "editor/PreviewHandle.h"
#include <gtest/gtest.h>

using namespace synth1x::editor;

TEST(PreviewHandle, EnvelopePointsOnlyEditTheirOwnAxes)
{
    for(bool amp:{false,true})
    {
        const EnvelopePreview plot(amp,40,50,80,60);
        const int attack=amp ? 25 : 15;
        const auto hit=[&](float u,float v) {
            return PreviewHandle::envelope(amp,plot,400,120,u*400,v*120,18);
        };
        const auto a=hit(plot.peak,1);
        EXPECT_EQ(a.horizontal.parameter,attack);
        EXPECT_EQ(a.vertical.parameter,-1);
        EXPECT_NEAR(a.horizontal.value(.25,23),.50,1.e-6);
        const auto knee=hit(plot.settled,plot.hold);
        EXPECT_EQ(knee.horizontal.parameter,attack+1);
        EXPECT_EQ(knee.vertical.parameter,attack+2);
        EXPECT_NEAR(knee.horizontal.value(.75,-26),.50,1.e-6);
        const auto keyOff=hit(plot.keyOff,plot.hold);
        EXPECT_EQ(keyOff.horizontal.parameter,-1);
        EXPECT_EQ(keyOff.vertical.parameter,attack+2);
        const auto end=hit(plot.end,0);
        EXPECT_EQ(end.horizontal.parameter,attack+3);
        EXPECT_EQ(end.vertical.parameter,-1);
        EXPECT_NEAR(end.horizontal.value(.4,49.2f),.9,1.e-6);
        EXPECT_EQ(end.horizontal.value(.4,-500),0.);
        EXPECT_EQ(end.horizontal.value(.4,500),1.);
        EXPECT_FALSE(hit(.50f,.95f));
    }
}

TEST(PreviewHandle, ClosestVertexWinsOnSmallEnvelopes)
{
    const EnvelopePreview plot(false,127,127,0,0);
    const auto hit=[&](float u) {
        return PreviewHandle::envelope(false,plot,150,70,u*150,0,18);
    };
    EXPECT_EQ(hit(plot.settled).horizontal.parameter,16);
    EXPECT_EQ(hit(plot.keyOff).horizontal.parameter,-1);
    EXPECT_EQ(hit(plot.end).horizontal.parameter,18);
}

TEST(PreviewHandle, VerticalMotionTracksTheVisibleSustainLevel)
{
    for(bool amp:{false,true})
    {
        const EnvelopePreview plot(amp,60,50,85,90);
        const auto handle=PreviewHandle::envelope(amp,plot,400,100,280,plot.hold*100,18);
        const double start=85./127;
        EXPECT_EQ(handle.vertical.value(start,0),start);
        EXPECT_EQ(handle.vertical.value(start,-120),0.);
        EXPECT_EQ(handle.vertical.value(start,120),1.);
        for(int i=0;i<=254;++i)
        {
            const float dial=i*.5f;
            const float y=EnvelopePreview::sustainLevel(amp,dial);
            EXPECT_NEAR(handle.vertical.value(start,(y-plot.hold)*100)*127,dial,.001) << dial;
        }
    }
}

TEST(PreviewHandle, FilterGuidesTrackCutoffResonanceAndSignedDepth)
{
    const FilterSweep plot(64,79);
    const float span=400*FilterSweep::position(16000.);
    const auto hit=[&](float index) {
        const float x=400*FilterSweep::position(FilterSweep::hertz(index));
        return PreviewHandle::response(plot,400,100,x,25,1);
    };
    const auto cut=hit(plot.base);
    EXPECT_EQ(cut.horizontal.parameter,19);
    EXPECT_EQ(cut.vertical.parameter,20);
    EXPECT_NEAR(cut.horizontal.value(0,span*1023/2048),.5,1.e-6);
    EXPECT_NEAR(cut.vertical.value(.4,20),.6,1.e-6);
    const auto env=hit(plot.peak);
    EXPECT_EQ(env.horizontal.parameter,21);
    EXPECT_EQ(env.vertical.parameter,-1);
    EXPECT_NEAR(env.horizontal.value(79./127,-span/2)*127,47.,1.e-5);
    EXPECT_FALSE(hit(200));
}

TEST(PreviewHandle, LabelsSeparateCoincidentGuidesAndClippedPeaksMoveImmediately)
{
    const auto label=[](float depth,float x) {
        return PreviewHandle::response(FilterSweep(64,depth),400,100,x,110,1);
    };
    const FilterSweep neutral(64,63);
    const float x=400*FilterSweep::position(FilterSweep::hertz(neutral.base));
    EXPECT_EQ(PreviewHandle::response(neutral,400,100,x,70,1).horizontal.parameter,19);
    EXPECT_EQ(label(63,100).horizontal.parameter,19);
    EXPECT_EQ(label(63,300).horizontal.parameter,21);
    EXPECT_FALSE(label(63,200));
    for(double start:{0.,1.})
    {
        const auto env=label(float(start*127),300);
        const float delta=start ? -25.f : 25.f;
        EXPECT_EQ(env.horizontal.value(start,0),start);
        EXPECT_EQ(env.horizontal.value(start,-delta),start);
        const FilterSweep moved(64,float(env.horizontal.value(start,delta)*127));
        const float change=moved.peak-(start ? 1023.f : 0.f);
        EXPECT_NEAR(change*400*FilterSweep::position(16000.)/1024,delta,.001);
    }
}
