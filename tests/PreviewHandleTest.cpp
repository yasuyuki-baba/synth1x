#include "editor/PreviewPoint.h"
#include <gtest/gtest.h>

using namespace synth1x::editor;

static PreviewHandle envelopeHit(bool amp,const EnvelopePreview& plot,float w,float h,float x,float y)
{
    auto points=PreviewPoint::envelope(amp,plot);
    for(auto& point:points) point=point.placed(0,h,w,h);
    return PreviewPoint::nearest(points,x,h-y,18);
}

TEST(PreviewHandle, EnvelopePointsOnlyEditTheirOwnAxes)
{
    for(bool amp:{false,true})
    {
        const EnvelopePreview plot(amp,40,50,80,60);
        const int attack=amp ? 25 : 15;
        const auto hit=[&](float u,float v) {
            return envelopeHit(amp,plot,400,120,u*400,v*120);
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
        return envelopeHit(false,plot,150,70,u*150,0);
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
        const auto handle=envelopeHit(amp,plot,400,100,280,plot.hold*100);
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

TEST(PreviewHandle, PulseEdgeFollowsTheReversedSharedWidthDial)
{
    const auto point=PreviewPoint::pulse(63.5f).placed(30,150,200,100);
    EXPECT_FLOAT_EQ(point.u,105);
    EXPECT_FLOAT_EQ(point.v,100);
    EXPECT_EQ(point.edit.horizontal.parameter,8);
    EXPECT_EQ(point.edit.vertical.parameter,-1);
    EXPECT_NEAR(point.edit.horizontal.value(.5,-10),.7,1.e-6);
    EXPECT_NEAR(point.edit.horizontal.value(.5,10),.3,1.e-6);
}

TEST(PreviewHandle, RateAndAmountTrackBothLfoPlotsAtDifferentScales)
{
    for(int id:{43,48})
        for(float scale:{.5f,1.f,2.f})
        {
            const auto mark=PreviewPoint::lfo(id,63.5f,0).placed(10,330,400*scale,100*scale);
            EXPECT_FLOAT_EQ(mark.u,10+200*scale);
            EXPECT_FLOAT_EQ(mark.v,330-50*scale);
            EXPECT_EQ(mark.edit.horizontal.parameter,id);
            EXPECT_EQ(mark.edit.vertical.parameter,id+1);
            EXPECT_NEAR(mark.edit.horizontal.value(.5,100*scale),.75,1.e-6);
            EXPECT_NEAR(mark.edit.vertical.value(0,23*scale),.5,1.e-6);
        }
}

TEST(PreviewHandle, VoiceCountsSnapWithinTheMusicalRangeAndKeepLegacyWordsOnReturn)
{
    const PreviewHandle::Axis poly{94,310},unison{93,70};
    EXPECT_EQ(poly.value(16./127,4),16./127);
    EXPECT_EQ(poly.value(16./127,6),17./127);
    EXPECT_EQ(poly.value(0,-10),31./127);
    EXPECT_EQ(poly.value(0,10),0);
    EXPECT_EQ(poly.value(1,0),1);
    EXPECT_EQ(poly.value(16./127,-500),1./127);
    EXPECT_EQ(poly.value(16./127,500),32./127);
    EXPECT_EQ(unison.value(4./127,20),6./127);
    EXPECT_EQ(unison.value(4./127,-90),1./127);
    EXPECT_EQ(unison.value(4./127,90),8./127);
}

TEST(PreviewHandle, BothUnisonEndpointsTrackTheSameSpreadAndNonlinearDetune)
{
    const auto plot=unisonPreview(5,64,64,24);
    EXPECT_FALSE(PreviewPoint::unison(plot,2).edit);
    EXPECT_FALSE(PreviewPoint::unison(unisonPreview(1,64,64,24),0).edit);
    for(int index:{0,4})
    {
        const auto point=PreviewPoint::unison(plot,index).placed(0,120,300,120);
        EXPECT_EQ(point.edit.horizontal.parameter,84);
        EXPECT_EQ(point.edit.vertical.parameter,75);
        EXPECT_NEAR(point.edit.horizontal.value(64./127,index ? 75 : -75)*127,96,1.e-5);
        for(int step=0;step<=254;++step)
        {
            const float dial=step*.5f;
            const auto moved=PreviewPoint::unison(unisonPreview(5,dial,64,24),index).placed(0,120,300,120);
            EXPECT_NEAR(point.edit.vertical.value(64./127,point.v-moved.v)*127,dial,.001);
        }
    }
    const auto voices=unisonPreview(2,0,64,24);
    const std::array pair{PreviewPoint::unison(voices,0),PreviewPoint::unison(voices,1)};
    EXPECT_GT(PreviewPoint::nearest(pair,.5f,.5f,.1f).vertical.travel,0);
    EXPECT_FALSE(PreviewPoint::nearest(pair,.1f,.2f,.1f));
}

TEST(PreviewHandle, EffectSkipsTheUnusedRingModulatorControl)
{
    for(int type=0;type<10;++type)
    {
        const auto point=PreviewPoint::effect(float(type),30,20);
        EXPECT_EQ(point.edit.horizontal.parameter,79);
        EXPECT_EQ(point.edit.vertical.parameter,type==4 ? -1 : 80);
    }
}

TEST(PreviewHandle, EqualizerEditsThePeakingBandOnLogFrequencyAndDbAxes)
{
    const auto point=PreviewPoint::equalizer(0,64).placed(0,120,600,120);
    EXPECT_NEAR(point.u,200*std::log10(50./20),.001);
    EXPECT_FLOAT_EQ(point.v,60);
    EXPECT_EQ(point.edit.horizontal.parameter,61);
    EXPECT_EQ(point.edit.vertical.parameter,62);
    const double dial=point.edit.horizontal.value(0,200);
    EXPECT_NEAR(50*std::pow(320.,dial),500,.001);
    EXPECT_NEAR(point.edit.vertical.value(64./127,12),64./127+.12,1.e-6);
}
