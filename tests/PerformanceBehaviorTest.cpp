#include "support/MidiMessages.h"
#include "support/PooledTestVoice.h"
#include <gtest/gtest.h>
#include "../tools/host_scenarios.h"
#include "midi/ControllerRuntime.h"
#include "SynthEngine.h"
#include "patch/PatchFormat.h"
#include <array>
#include <vector>
#include <set>

namespace
{
struct Event { int frame; uint8_t status, first, second; };
// Events are absolute and stably ordered. Each is enqueued once in the owning
// half-open callback interval; this preserves simultaneous and boundary events.
std::vector<double> render(const std::vector<Event>& events, const std::vector<int>& sizes,
                          const std::string& patch=hostvalidation::patch(), int total=16384)
{
    synth1x::host::ProcessorBridge processor;
    std::string error;
    if (!processor.loadPatch(patch, error)) throw std::runtime_error(error);
    processor.prepare(48000, *std::max_element(sizes.begin(), sizes.end()));
    std::vector<double> result;
    size_t next=0, block=0;
    for (int start=0; start<total;)
    {
        const int frames=std::min(sizes[block++ % sizes.size()], total-start);
        while (next<events.size() && events[next].frame<start+frames)
        {
            const auto& event=events[next++];
            EXPECT_GE(event.frame, start);
            EXPECT_TRUE(processor.enqueueMidi(event.frame-start, event.status, event.first, event.second));
        }
        std::vector<double> left(frames), right(frames);
        EXPECT_TRUE(processor.process(left.data(), right.data(), frames, 120));
        for (int i=0; i<frames; ++i)
        {
            EXPECT_TRUE(std::isfinite(left[i])); EXPECT_TRUE(std::isfinite(right[i]));
            result.push_back(left[i]); result.push_back(right[i]);
        }
        start+=frames;
    }
    EXPECT_EQ(next, events.size());
    return result;
}
double energy(const std::vector<double>& audio, int begin, int end)
{
    double result=0;
    for (int i=begin*2; i<end*2; ++i) result+=double(audio[i])*audio[i];
    return result;
}
}

TEST(PerformanceBehavior, FractionalPortamentoTimeChangesRepeatedNoteAudio)
{
    const std::vector<Event> events{{0,0x90,60,100},{1024,0x90,72,100},{1152,0x80,60,0},
        {4096,0x90,67,100},{4224,0x80,72,0},{8192,0x80,67,0}};
    for(int mode:{1,2})
    {
        const auto patch=[&](const std::string& dial) {
            auto source=hostvalidation::processor();
            hostvalidation::load(*source,hostvalidation::patch(1,mode));
            auto modern=synth1x::parseContinuousPatch(source->savePatch());
            modern.name="Fractional glide";modern.values[39]=std::stof(dial);
            return synth1x::formatContinuousPatch(modern);
        };
        const auto first=render(events,{64},patch("64.125"));
        const auto second=render(events,{64},patch("64.375"));
        EXPECT_NE(first,second);EXPECT_GT(energy(first,1024,8192),1e-8);
        EXPECT_GT(energy(second,1024,8192),1e-8);
    }
}

namespace
{
// A marker voice makes dispatch timing observable without oscillator/filter,
// RNG, receiver partitions or output-gain history. The dispatcher is production.
class MarkerVoice final : public synth1x::audio::Voice
{
public:
    bool canPlaySound(synth1x::audio::Sound*) override { return true; }
    void startNote(int note,float,synth1x::audio::Sound*,int) override { value=note; }
    void stopNote(float,bool) override { value=0; clearCurrentNote(); }
    void pitchWheelMoved(int) override {}
    void controllerMoved(int,int) override {}
    void renderNextBlock(synth1x::audio::AudioBuffer<float>& output,int start,int frames) override
    { for(int i=start;i<start+frames;++i) output.setSample(0,i,static_cast<float>(value)); }
private:
    int value=0;
};
std::vector<double> dispatch(const std::vector<Event>& events,const std::vector<int>& sizes)
{
    synth1x::dsp::CrtRandom arpRandom;synth1x::VoiceDispatcher dispatcher(arpRandom);
    dispatcher.addVoice(new MarkerVoice);
    dispatcher.addSound(new synth1x::SynthSound);
    dispatcher.arpeggiator.prepare(48000);
    std::vector<double> output;
    size_t block=0,next=0;
    for(int start=0;start<1024;)
    {
        const int frames=std::min(sizes[block++ % sizes.size()],1024-start);
        constexpr int prefix=7;
        synth1x::audio::AudioBuffer<float> audio(2,frames+2*prefix);
        audio.clear();
        synth1x::audio::MidiBuffer midi;
        while(next<events.size() && events[next].frame<start+frames)
        {
            const auto& e=events[next++];
            midi.addEvent(synth1x::audio::MidiMessage(e.status,e.first,e.second),prefix+e.frame-start);
        }
        dispatcher.renderRegion(audio,midi,prefix,frames);
        output.insert(output.end(),audio.getReadPointer(0)+prefix,audio.getReadPointer(0)+prefix+frames);
        for(int i=0;i<prefix;++i)
        { EXPECT_EQ(audio.getSample(0,i),0); EXPECT_EQ(audio.getSample(0,prefix+frames+i),0); }
        start+=frames;
    }
    EXPECT_EQ(next,events.size());
    return output;
}
}

TEST(PerformanceBehavior, DispatcherPreservesSamplePositionsAndSameTimeOrderAcrossBlocks)
{
    const std::vector<Event> events{{13,0x90,60,100},{63,0x80,60,0},
        {64,0x90,67,90},{64,0x80,67,0},{257,0x80,67,0},{257,0x90,72,100},
        {513,0xb0,64,127},{777,0x80,72,0},{900,0xb0,64,0}};
    std::vector<double> expected(1024);
    std::fill(expected.begin()+13,expected.begin()+63,60);
    std::fill(expected.begin()+257,expected.begin()+900,72);
    for(const auto& sizes : {std::vector<int>{256},std::vector<int>{64},
                             std::vector<int>{1,17,63,257,31}})
        EXPECT_EQ(dispatch(events,sizes),expected);
}

TEST(PerformanceBehavior, SustainKeepsReleasedKeysAudibleUntilPedalUp)
{
    const auto held=render({{0,0x90,60,100},{512,0xb0,64,127},{1024,0x80,60,0},
                            {4096,0xb0,64,0}}, {64});
    const auto released=render({{0,0x90,60,100},{1024,0x80,60,0}}, {64});
    EXPECT_GT(energy(held,2048,4096),0.01);
    // Release means inaudible (-100 dBFS RMS), not erased physical histories.
    EXPECT_LT(std::sqrt(energy(released,8192,16384)/(2*8192)),1e-5);
    EXPECT_LT(std::sqrt(energy(held,8192,16384)/(2*8192)),1e-5);
}

TEST(PerformanceBehavior, ResetControllersCentersOrdinaryBendWithoutLiftingSustain)
{
    const std::vector<Event> prefix{{0,0x90,60,100},{256,0xe0,0,96},
        {512,0xb0,64,127},{1024,0x80,60,0}};
    auto reset=prefix, center=prefix;
    reset.push_back({2048,0xb0,121,0}); center.push_back({2048,0xe0,0,64});
    reset.push_back({4096,0xb0,64,0}); center.push_back({4096,0xb0,64,0});
    const auto audio=render(reset,{64});
    EXPECT_EQ(audio,render(center,{64}));
    EXPECT_GT(energy(audio,2304,4096),0.01);
    EXPECT_LT(std::sqrt(energy(audio,8192,16384)/(2*8192)),1e-5);
}

TEST(PerformanceBehavior, PerformanceMessagesNeverModifySavedPatchOrSourceGetters)
{
    synth1x::host::ProcessorBridge processor;
    std::string error;
    ASSERT_TRUE(processor.loadPatch(hostvalidation::patch()+"50,127\n51,127\n86,45057\n87,19\n88,57344\n89,29\n",error));
    const auto saved=processor.saveState();
    std::array<double,129> values{};
    for (int i=0;i<129;++i) values[i]=processor.normalizedValue(i);
    processor.prepare(48000,64);
    std::array<double,64> left{},right{};
    // Mapping is lazy; establish the baseline at a callback boundary.
    ASSERT_TRUE(processor.process(left.data(),right.data(),64,120));
    std::array<int,99> controls{};
    ASSERT_TRUE(processor.readNativeControls(controls));
    const auto& routes=processor.engineForInspection().getRenderHistory().controllerRoutes;
    ASSERT_EQ(routes[0].destination,19); ASSERT_EQ(routes[1].destination,29);
    ASSERT_EQ(routes[0].sensitivity,1); ASSERT_EQ(routes[1].sensitivity,1);
    for (const auto& event : std::vector<Event>{{0,0x90,60,100},{0,0xb0,1,127},
             {0,0xe0,0,100},{0,0xb0,64,127},{0,0xb0,121,0},{0,0x80,60,0},{0,0xb0,64,0}})
    {
        ASSERT_TRUE(processor.enqueueMidi(0,event.status,event.first,event.second));
        ASSERT_TRUE(processor.process(left.data(),right.data(),64,120));
        EXPECT_EQ(processor.saveState(),saved);
        for (int i=0;i<129;++i) EXPECT_EQ(processor.normalizedValue(i),values[i])<<i;
        std::array<int,99> after{};
        ASSERT_TRUE(processor.readNativeControls(after));
        EXPECT_EQ(after,controls);
    }
}

TEST(ControllerBehavior, RoutedPanMatchesStaticBalanceOnHeldAndSubsequentNotes)
{
    const std::vector<Event> events{{0,0x90,60,40},{1024,0xb0,1,32},{2048,0xb0,1,127},
        {3072,0x80,60,0},{3584,0x90,60,90},{4608,0xb0,1,0}};
    constexpr int frames=6144;
    const auto patch=hostvalidation::patch()+"30,110\n";
    for(int depth:{0,127})
    {
        const auto routed=render(events,{256},patch+"50,"+std::to_string(depth)+"\n86,45057\n87,90\n",frames);
        const std::array<int,4> dials{64,depth==127 ? 96 : 31,depth==127 ? 127 : 0,64};
        const std::array<int,5> boundaries{0,1024,2048,4608,frames};
        for(size_t i=0;i<dials.size();++i)
        {
            const auto fixed=render(events,{256},patch+"87,-1\n90,"+std::to_string(dials[i])+"\n",frames);
            ASSERT_GT(energy(fixed,boundaries[i],boundaries[i+1]),0);
            EXPECT_TRUE(std::equal(fixed.begin()+2*boundaries[i],fixed.begin()+2*boundaries[i+1],
                                   routed.begin()+2*boundaries[i]))<<depth<<" at frame "<<boundaries[i];
        }
    }
}

TEST(ControllerBehavior, RoutedGateShortensTheCurrentArpStepAtTheMidiEvent)
{
    const auto patch = hostvalidation::patch() + "59,1\n33,18\n50,0\n89,-1\n91,1\n";
    for (uint8_t cc : {1, 2})
    {
        const auto route = patch + "86," + std::to_string(0xb000 + cc) + "\n";
        const std::vector<Event> events{{1024,0x90,60,100}, {1060,0xb0,cc,110}};
        // A 1000-frame step starts at 1024. The wheel takes gate 127 to 16
        // before its new release point, 125 frames into that step.
        for (int block : {64, 256})
        {
            SCOPED_TRACE(::testing::Message() << "CC" << int(cc) << ", block " << block);
            const auto routed = render(events, {block}, route + "34,127\n87,34\n", 2048);
            const auto fixed = render(events, {block}, route + "34,16\n87,-1\n", 2048);
            ASSERT_GT(energy(fixed, 1060, 1149), 0.01);
            EXPECT_EQ(routed, fixed);
        }
    }
}

TEST(ControllerBehavior, NeutralRoutesPreserveFractionalLevelAndOtherModulation)
{
    auto source = hostvalidation::processor();
    hostvalidation::load(*source, hostvalidation::patch());
    auto patch = synth1x::parseContinuousPatch(source->savePatch());
    patch.values[29] = 0.49f;
    patch.values[50] = 64;
    patch.values[51] = 127;
    patch.values[88] = 0xd000; // Channel aftertouch shares the level destination.
    patch.values[89] = 29;
    for (uint8_t cc : {1, 2})
    {
        SCOPED_TRACE(::testing::Message() << "CC" << int(cc));
        patch.values[86] = 0xb000 + cc;
        const std::vector<Event> events{{0,0x90,60,100}, {203,0xb0,cc,127}, {701,0xd0,63,0},
                                        {1001,0xb0,cc,32}, {1313,0xd0,0,0}, {1900,0xb0,cc,0}};
        patch.values[87] = -1;
        const auto reference = render(events, {256}, synth1x::formatContinuousPatch(patch), 2560);
        patch.values[87] = 29;
        const auto routed = render(events, {256}, synth1x::formatContinuousPatch(patch), 2560);
        EXPECT_EQ(routed, reference);
        EXPECT_GT(energy(routed, 350, 600), 0);
        EXPECT_GT(energy(routed, 800, 1000), 100 * energy(routed, 350, 600));

        // A neutral level event must also leave modulation of a different destination intact.
        patch.values[89] = 90; // Aftertouch pans right while the wheel is moving.
        const auto panned = render(events, {256}, synth1x::formatContinuousPatch(patch), 2560);
        patch.values[87] = -1;
        EXPECT_EQ(panned, render(events, {256}, synth1x::formatContinuousPatch(patch), 2560));
        patch.values[89] = 29;
    }
}

TEST(ControllerBehavior, OppositeOffsetsRestoreTheFractionalLevelBeforeTheNextNote)
{
    auto source = hostvalidation::processor();
    hostvalidation::load(*source, hostvalidation::patch());
    auto patch = synth1x::parseContinuousPatch(source->savePatch());
    patch.values[29] = 0.49f;
    patch.values[86] = 0xb001;
    patch.values[88] = 0xb002;
    patch.values[50] = 127;
    patch.values[51] = 0;
    const std::vector<Event> events{{32,0xb0,1,100}, {66,0xb0,2,100}, {113,0x90,60,100}};
    patch.values[87] = patch.values[89] = -1;
    const auto dry = render(events, {256}, synth1x::formatContinuousPatch(patch), 1024);
    ASSERT_GT(energy(dry, 113, 256), 0);
    patch.values[87] = patch.values[89] = 29;
    const auto cancelled = render(events, {256}, synth1x::formatContinuousPatch(patch), 1024);
    EXPECT_EQ(cancelled, dry);
}

TEST(ControllerBehavior, RoutesSumBeforeClampingAndSelectiveResetPreservesOtherInputs)
{
    using namespace synth1x::midi;
    ControllerRuntime runtime;
    const std::array<ControllerRoute,2> routes{{{45057,19,64,0,127,1},
                                               {57344,19,64,0,127,-1}}};
    const auto ignore=[](const ControllerRoute&,std::optional<int>){};
    runtime.message(0xb0,1,127,routes,ignore);
    EXPECT_EQ(runtime.dial(0,routes),127);
    runtime.message(0xe0,0,96,routes,ignore); // Half positive bend subtracts 64.
    EXPECT_EQ(runtime.dial(0,routes),127);
    runtime.message(0xb0,1,95,routes,ignore);
    EXPECT_EQ(runtime.dial(0,routes),95); // Sum 64 + 95/127*128 - 64 before clamp.
    runtime.message(0xb0,1,0,routes,ignore);
    EXPECT_EQ(runtime.dial(0,routes),0);
    runtime.reset({false,true});
    EXPECT_EQ(runtime.dial(0,routes),std::nullopt);
    runtime.message(0xb0,1,64,routes,ignore);
    const auto wheel=runtime.inputs[0];
    runtime.reset({false,true});
    EXPECT_EQ(runtime.inputs[0],wheel);
    runtime.reset();
    EXPECT_EQ(runtime.dial(0,routes),std::nullopt);
}

TEST(PerformanceBehavior, BendUsesOneReceiverWithChannelIsolationAndNativeOmniIngress)
{
    for(bool omni:{false,true})
    {
        synth1x::SynthEngine engine;
        auto history=engine.getRenderHistory();history.nativeMidiRoutingLoadHistory=omni;
        engine.setRenderHistory(history);engine.getParams().pitchBendRange=12;
        engine.prepareToPlay(44100,64);
        synth1x::audio::AudioBuffer<float> output(2,64);
        synth1x::audio::MidiBuffer midi;
        midi.addEvent(synth1x::test::pitchWheel(2,16383),0);
        engine.render(output,midi,0,64);
        const int channel=omni ? 1 : 2;
        EXPECT_EQ(engine.pitchBendWords(channel),(std::array<int,4>{2,63,1,4}));
        EXPECT_EQ(engine.pitchBendWords(omni ? 2 : 1),(std::array<int,4>{0,0,0,0}));
        midi.clear();midi.addEvent(synth1x::audio::MidiMessage::controllerEvent(2,121,0),0);
        engine.render(output,midi,0,64);
        EXPECT_EQ(engine.pitchBendWords(channel),(std::array<int,4>{0,0,0,0}));
    }
}

TEST(ControllerBehavior, WheelUsesConfiguredFmAndFilterRoutesWithoutChangingStoredControls)
{
    const std::vector<Event> notes{{0,0x90,60,100},{8192,0x80,60,0}};
    auto moved=notes;moved.insert(moved.begin()+1,{1024,0xb0,1,127});
    for(int destination:{19,45})
    {
        const auto patch=hostvalidation::patch()+"19,40\n50,127\n86,45057\n87,"+std::to_string(destination)+"\n";
        const auto steady=render(notes,{64},patch);
        const auto changed=render(moved,{64},patch);
        EXPECT_EQ(std::vector<double>(steady.begin(),steady.begin()+2048),
                  std::vector<double>(changed.begin(),changed.begin()+2048));
        EXPECT_NE(steady,changed)<<destination;
    }
}

TEST(ControllerBehavior, SelectableCcAndChannelPressureReachBothRoutesAtTheirSampleOffset)
{
    constexpr int eventFrame = 1037;
    for (int slot : {0, 1})
        for (int cc = 1; cc <= 12; ++cc)
        {
            const bool pressure = cc == 12;
            const int source = pressure ? 0xd000 : 0xb000 + cc;
            SCOPED_TRACE(::testing::Message() << "slot " << slot << ", source " << source);
            const int sourceIndex = 86 + 2 * slot;
            synth1x::host::ProcessorBridge processor;
            const auto patch = hostvalidation::patch() + "19,40\n" + std::to_string(50 + slot) +
                ",127\n" + std::to_string(sourceIndex) + "," + std::to_string(source) + "\n" +
                std::to_string(sourceIndex + 1) + ",19\n";
            const auto capture = [&](int value) {
                const std::vector<Event> events{{0,0x90,60,100},
                    {eventFrame, static_cast<uint8_t>(pressure ? 0xd2 : 0xb2),
                     static_cast<uint8_t>(pressure ? value : cc), static_cast<uint8_t>(pressure ? 0 : value)},
                    {4096,0x80,60,0}};
                return render(events, {64}, patch, 4608);
            };
            const auto low = capture(0);
            const auto high = capture(127);
            EXPECT_TRUE(std::equal(low.begin(), low.begin() + 2 * eventFrame, high.begin()));
            EXPECT_NE(low, high);

            std::string error;
            ASSERT_TRUE(processor.loadPatch(patch, error)) << error;
            const auto saved = processor.saveState();
            processor.prepare(48000, 64);
            std::array<float,64> left{}, right{};
            ASSERT_TRUE(processor.enqueueMidi(13, pressure ? 0xd2 : 0xb2, pressure ? 127 : cc, pressure ? 0 : 127));
            ASSERT_TRUE(processor.process(left.data(), right.data(), 64, 120));
            EXPECT_EQ(processor.saveState(), saved);
        }
}

TEST(ControllerBehavior, ChannelVolumeChangesOutputWithBothRoutesDisabled)
{
    constexpr int eventFrame = 1037;
    constexpr int settledFrame = 2048;
    const auto patch = hostvalidation::patch() + "86,45057\n87,-1\n88,45057\n89,-1\n";
    const auto capture = [&](int volume) {
        return render({{0,0x90,60,100},{eventFrame,0xb0,7,static_cast<uint8_t>(volume)}},
                      {64}, patch, 4096);
    };
    const auto initial = capture(64);
    const auto muted = capture(0);
    const auto louder = capture(127);
    EXPECT_TRUE(std::equal(initial.begin(), initial.begin() + 2 * eventFrame, muted.begin()));
    EXPECT_TRUE(std::equal(initial.begin(), initial.begin() + 2 * eventFrame, louder.begin()));
    const auto normalEnergy = energy(initial, settledFrame, 4096);
    ASSERT_GT(normalEnergy, 0);
    EXPECT_EQ(energy(muted, settledFrame, 4096), 0);
    EXPECT_NEAR(std::sqrt(energy(louder, settledFrame, 4096) / normalEnergy), 3.49821, .0001);
}

TEST(PerformanceBehavior, OrdinaryBendAdvancesWithoutAnLfoProvider)
{
    synth1x::RenderControls controls;controls.pitchBendRange=12;
    synth1x::dsp::CrtRandom arpRandom;synth1x::VoiceDispatcher dispatcher(arpRandom);dispatcher.params=&controls;
    dispatcher.setCurrentPlaybackSampleRate(44100);
    dispatcher.addSound(new synth1x::SynthSound);
    auto* voice=new synth1x::test::PooledTestVoice(controls);voice->prepare(44100);dispatcher.addVoice(voice);
    synth1x::audio::AudioBuffer<float> audio(2,64);audio.clear();
    synth1x::audio::MidiBuffer midi;
    midi.addEvent(synth1x::test::pitchWheel(2,16383),0);
    midi.addEvent(synth1x::audio::MidiMessage::noteOn(2,69,1.f),0);
    dispatcher.renderRegion(audio,midi,0,64);
    EXPECT_NEAR(voice->getCurrentFrequency(),440*std::pow(2.,4./128),.001);
    EXPECT_EQ(dispatcher.pitchBendWords(2),(std::array<int,4>{2,63,1,4}));
    EXPECT_EQ(dispatcher.pitchBendWords(1),(std::array<int,4>{0,0,0,0}));
}

TEST(PerformanceBehavior, DoubleHostOutputIsAnExactWideningOfFloatDsp)
{
    for(int factor:{1,2,4})
    {
        auto first=hostvalidation::processor(),second=hostvalidation::processor();
        for(auto* processor:{first.get(),second.get()})
        {
            hostvalidation::load(*processor,hostvalidation::patch(2,1));
            processor->setOversamplingFactor(factor);processor->prepare(48000,64);
        }
        synth1x::audio::AudioBuffer<double> precise(2,64);
        synth1x::audio::AudioBuffer<float> narrow(2,64);
        synth1x::audio::MidiBuffer midi;hostvalidation::notes(midi,1);
        for(int block=0;block<20;++block)
        {
            hostvalidation::process(*first,precise,midi);hostvalidation::process(*second,narrow,midi);
            midi.clear();
            for(int channel=0;channel<2;++channel)for(int frame=0;frame<64;++frame)
            {
                const double value=precise.getSample(channel,frame);
                ASSERT_TRUE(std::isfinite(value));
                EXPECT_EQ(narrow.getSample(channel,frame),static_cast<float>(value));
                EXPECT_EQ(value,static_cast<double>(narrow.getSample(channel,frame)));
            }
        }
    }
}

TEST(PerformanceBehavior, SameTimeLegatoReplacementRetainsPhysicalAmplitudePhase)
{
    auto reference=hostvalidation::processor(),replacement=hostvalidation::processor();
    for(auto* processor:{reference.get(),replacement.get()}){
        hostvalidation::load(*processor,hostvalidation::patch(1,2)+"25,90\n26,100\n27,100\n");
        processor->prepare(48000,64);
        ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        std::array<float,64> left{},right{};
        for(int i=0;i<8;++i)ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    }
    std::array<int,13> before{};
    ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*reference,0,before));
    ASSERT_GT(before[12],0);
    ASSERT_TRUE(reference->enqueueMidi(31,176,64,0));
    ASSERT_TRUE(replacement->enqueueMidi(31,128,60,0));
    ASSERT_TRUE(replacement->enqueueMidi(31,176,64,0));
    ASSERT_TRUE(replacement->enqueueMidi(31,144,60,100));
    std::array<float,64> left{},right{};
    ASSERT_TRUE(reference->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(replacement->process(left.data(),right.data(),64,120));
    std::array<int,13> expected{},actual{};
    ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*reference,0,expected));
    ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*replacement,0,actual));
    EXPECT_EQ(actual[10],expected[10]);EXPECT_EQ(actual[11],expected[11]);EXPECT_EQ(actual[12],expected[12]);
}

TEST(PerformanceBehavior, NativeMonoChordStartsOnlyTheLatestPendingKey)
{
    for(int mode:{1,2})
    {
        const auto patch=hostvalidation::patch(1,mode)+"39,64\n90,0\n";
        for(const auto& keys:{std::array<int,3>{48,60,67},std::array<int,3>{67,60,48}})
        {
            const auto single=render({{13,144,static_cast<uint8_t>(keys[2]),100}},{64},patch,512);
            const std::vector<Event> chord{{13,144,static_cast<uint8_t>(keys[0]),80},
                {13,144,static_cast<uint8_t>(keys[1]),90},
                {13,144,static_cast<uint8_t>(keys[2]),100}};
            EXPECT_EQ(render(chord,{64},patch,512),single);
            auto released=chord;
            released.push_back({255,128,static_cast<uint8_t>(keys[2]),0});
            released.push_back({255,128,static_cast<uint8_t>(keys[1]),0});
            released.push_back({255,128,static_cast<uint8_t>(keys[0]),0});
            EXPECT_EQ(render(released,{64},patch,512),render({
                {13,144,static_cast<uint8_t>(keys[2]),100},
                {255,128,static_cast<uint8_t>(keys[2]),0}},{64},patch,512));
            auto cancelled=chord;
            cancelled.push_back({13,128,static_cast<uint8_t>(keys[2]),0});
            EXPECT_EQ(render(cancelled,{64},patch,512),
                render({{13,144,static_cast<uint8_t>(keys[1]),90}},{64},patch,512));
        }
    }
}

TEST(PerformanceBehavior, PolyphonicChordAssignsRecentKeysToFirstPhysicalCores)
{
    for(const auto& keys:{std::array<int,3>{48,60,67},std::array<int,3>{67,48,60},std::array<int,3>{67,60,48}})
    for(int frames:{64,127,257})
    {
        auto chord=hostvalidation::processor();
        hostvalidation::load(*chord,hostvalidation::patch());chord->prepare(48000,frames);
        for(int key:keys)ASSERT_TRUE(chord->enqueueMidi(13,144,key,100));
        std::array<float,257> left{},right{};
        ASSERT_TRUE(chord->process(left.data(),right.data(),frames,120));
        for(size_t slot=0;slot<keys.size();++slot)
        {
            auto single=hostvalidation::processor();
            hostvalidation::load(*single,hostvalidation::patch());single->prepare(48000,frames);
            ASSERT_TRUE(single->enqueueMidi(13,144,keys[2-slot],100));
            ASSERT_TRUE(single->process(left.data(),right.data(),frames,120));
            std::array<uint32_t,9> actual{},expected{};
            ASSERT_TRUE(synth1x::readPhysicalCoreWords(*chord,slot,actual));
            ASSERT_TRUE(synth1x::readPhysicalCoreWords(*single,0,expected));
            EXPECT_EQ(actual[2],expected[2]);EXPECT_EQ(actual[3],expected[3]);
        }
    }
}

TEST(PerformanceBehavior, CancelledAndRepeatedPendingKeysDoNotStartExtraVoices)
{
    const auto patch=hostvalidation::patch()+"90,0\n";
    const auto expected=render({{13,144,67,100}}, {64},patch);
    for(const auto& events:{std::vector<Event>{{13,144,60,75},{13,128,60,0},{13,144,67,100}},
                             std::vector<Event>{{13,144,67,42},{13,144,67,100}}})
        EXPECT_EQ(render(events,{64},patch),expected);
}

TEST(PerformanceBehavior, PolyphonicAdmissionIgnoresOlderPendingKeysBeyondCapacity)
{
    const auto patch=hostvalidation::patch()+"90,0\n94,2\n";
    for(const auto& sizes:{std::vector<int>{64},std::vector<int>{1,17,64,127,63,32,257}})
        EXPECT_EQ(render({{13,144,48,100},{13,144,60,100},{13,144,67,100}},sizes,patch),
                  render({{13,144,60,100},{13,144,67,100}},sizes,patch));
}

TEST(PerformanceBehavior, PedalHeldPendingKeyReleasesAfterPedalUp)
{
    const auto audio=render({{0,176,64,127},{0,144,60,100},{0,128,60,0},{1024,176,64,0}}, {64});
    EXPECT_GT(energy(audio,512,1024),0.01);
    EXPECT_LT(std::sqrt(energy(audio,8192,16384)/(2*8192)),1e-5);
}

TEST(PerformanceBehavior, FineSettersPreserveTheirDistinctFrequencyRefreshRules)
{
    const auto patch=hostvalidation::patch()+"9,1\n11,64\n12,127\n13,127\n";
    auto edited=hostvalidation::processor(),target=hostvalidation::processor();
    hostvalidation::load(*edited,patch);hostvalidation::load(*target,patch+"2,68\n");
    std::array<float,64> left{},right{};
    for(auto* processor:{edited.get(),target.get()})
    {
        processor->prepare(48000,64);ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    }
    edited->setNormalizedValue(2,68.0f/127.0f);
    for(int block=0;block<64;++block)ASSERT_TRUE(edited->process(left.data(),right.data(),64,120));
    std::array<uint32_t,9> held{},unchanged{},refreshed{},expected{};
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*edited,0,held));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*target,0,expected));
    ASSERT_NE(held[3],expected[3]);
    // A master-fine edit inside the zero band does not refresh the frequency.
    edited->setNormalizedValue(72,65.0f/127.0f);
    ASSERT_TRUE(edited->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*edited,0,unchanged));
    EXPECT_EQ(unchanged[3],held[3]);
    // OSC2 Fine republishes even when its resolved fine value is still zero.
    edited->setNormalizedValue(3,65.0f/127.0f);
    ASSERT_TRUE(edited->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*edited,0,refreshed));
    EXPECT_EQ(refreshed[3],expected[3]);
}

TEST(PerformanceBehavior, LiveFmBaseSetterStartsTheFullSlewHorizon)
{
    auto processor=hostvalidation::processor();
    hostvalidation::load(*processor,hostvalidation::patch()+"45,40\n");
    processor->prepare(48000,64);ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
    std::array<float,64> left{},right{};
    for(int block=0;block<8;++block)ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    processor->setNormalizedValue(45,56.0f/127.0f);
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    std::array<uint32_t,7> words{};ASSERT_TRUE(synth1x::readPhysicalFmWords(*processor,0,words));
    EXPECT_EQ(words[2],4800u-64u);EXPECT_EQ(words[5],4800u);
}

TEST(PerformanceBehavior, KeyboardToggleRefreshesTheCurrentCoarseFrequency)
{
    const auto patch=hostvalidation::patch()+"9,1\n11,64\n12,127\n13,127\n";
    auto edited=hostvalidation::processor(),fixed=hostvalidation::processor();
    hostvalidation::load(*edited,patch);hostvalidation::load(*fixed,patch+"2,68\n4,0\n");
    std::array<float,64> left{},right{};
    for(auto* processor:{edited.get(),fixed.get()})
    {
        processor->prepare(48000,64);ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    }
    edited->setNormalizedValue(2,68.0f/127.0f);
    for(int block=0;block<64;++block)ASSERT_TRUE(edited->process(left.data(),right.data(),64,120));
    edited->setNormalizedValue(4,0);
    ASSERT_TRUE(edited->process(left.data(),right.data(),64,120));
    std::array<uint32_t,9> actual{},expected{};
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*edited,0,actual));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*fixed,0,expected));
    EXPECT_EQ(actual[3],expected[3]);
}

TEST(PerformanceBehavior, MidiRegionsDefinePitchBendStepsBeforeWorkspaceLimits)
{
    for(int rate:{44100,48000})for(int frames:{257,513})for(int position:{1,13,60,128,255,256})
    {
        auto processor=hostvalidation::processor();
        hostvalidation::load(*processor,hostvalidation::patch()+"40,12\n");
        processor->prepare(rate,frames);
        ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        std::vector<float> left(frames),right(frames);
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(processor->enqueueMidi(position,224,127,127));
        ASSERT_TRUE(processor->process(left.data(),right.data(),frames,120));
        const auto bend=processor->engineForInspection().nativeBendWords();
        const int steps=(frames-position+31)/32;
        EXPECT_EQ(bend[0],steps);EXPECT_EQ(bend[1],63);EXPECT_EQ(bend[2],1);
        EXPECT_EQ(bend[3],(steps*12*128)/63/12);
    }
}

TEST(PerformanceBehavior, LargeBendCallbackMatchesItsExplicitMidiRegions)
{
    const std::vector<Event> events{{0,144,60,100},{60,224,127,127}};
    // These schedules have the same internal MIDI/workspace/receiver spans;
    // this does not assert arbitrary callback partition invariance.
    const auto patch=hostvalidation::patch()+"40,12\n";
    EXPECT_EQ(render(events,{257},patch,257),render(events,{60,197},patch,257));
}

TEST(PerformanceBehavior, FirstArpeggioStepFollowsActualHostCallbackLengths)
{
    const auto held=hostvalidation::patch()+"27,0\n";
    const auto arpeggio=held+"59,1\n31,2\n32,0\n33,11\n34,64\n";
    const std::vector<Event> events{{13,144,60,100}};
    // The entire excerpt precedes the first gate. A generated note and an
    // ordinary note at the same offset therefore share every VCA dispatch.
    for(const auto& sizes : std::vector<std::vector<int>>{{32},{64},{96},{128},{192},{256},{511},{17,256,32}})
    {
        const auto expected=render(events,sizes,held,856);
        ASSERT_GT(energy(expected,13,300),0.001);
        EXPECT_EQ(render(events,sizes,arpeggio,856),expected)<<sizes.front();
    }
}

TEST(PerformanceBehavior, UpcomingMidiBoundsArpeggioGainAtRegionEnd)
{
    const auto plain=hostvalidation::patch();
    const auto arpeggio=plain+"59,1\n31,2\n32,0\n33,11\n34,127\n";
    const auto actual=render({{0,144,60,100},{31,176,7,0}},{64},arpeggio,64);
    const auto expected=render({{0,144,60,100}},{31,33},plain,64);
    // Before the no-op input, one held ARP note and one ordinary note share
    // the same 31-frame gain horizon and physical synthesis trajectory.
    for(size_t sample=0;sample<31u*2;++sample)EXPECT_EQ(actual[sample],expected[sample])<<sample;
}

TEST(PerformanceBehavior, MonoAndLegatoPauseUnisonCoresBeyondPolyphony)
{
    using Phase=synth1x::dsp::AmplitudeEnvelope::Phase;
    for(int mode:{1,2})
    {
        SCOPED_TRACE(mode);
        auto processor=hostvalidation::processor();
        hostvalidation::load(*processor,hostvalidation::patch(4,mode)+"94,2\n91,63\n");
        processor->prepare(44100,64);
        ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        std::array<float,64> left{},right{};
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        std::array<uint32_t,9> sounding{},paused{},actual{};
        std::array<int,13> pausedEnvelope{},actualEnvelope{};
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,0,sounding));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,paused));
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,pausedEnvelope));
        ASSERT_NE(pausedEnvelope[10],static_cast<int>(Phase::Idle));

        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,0,actual));
        EXPECT_NE(actual[0],sounding[0]);
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));
        EXPECT_EQ(actual,paused);
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,actualEnvelope));
        EXPECT_EQ(actualEnvelope,pausedEnvelope);

        const auto& polyphony=processor->parameter(94);
        const auto setPolyphony=[&](int count) {
            processor->setNormalizedValue(94,(count-polyphony.minimum)/(polyphony.maximum-polyphony.minimum));
        };
        setPolyphony(3);
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));
        EXPECT_NE(actual[0],paused[0]);
        const auto resumed=actual;
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,3,actualEnvelope));
        EXPECT_EQ(actualEnvelope[10],static_cast<int>(Phase::Release));

        setPolyphony(2);
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));
        EXPECT_EQ(actual,resumed);
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,actualEnvelope));
        EXPECT_EQ(actualEnvelope[10],static_cast<int>(Phase::Release));
        setPolyphony(4);
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));
        EXPECT_NE(actual[0],resumed[0]);
    }
}

TEST(PerformanceBehavior, LargerLegatoGroupAdmitsCoresWithoutRetriggeringContinuingCores)
{
    for(int initial:{1,2,4})
    for(bool chord:{false,true})
    {
        auto processor=hostvalidation::processor();
        hostvalidation::load(*processor,hostvalidation::patch(initial)+"25,90\n22,127\n19,64\n");
        processor->prepare(48000,64);
        if(chord){ASSERT_TRUE(processor->enqueueMidi(0,144,48,100));ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));}
        ASSERT_TRUE(processor->enqueueMidi(0,144,67,100));
        std::array<float,64> left{},right{};
        for(int block=0;block<8;++block)ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        std::array<int,13> held{};
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,0,held));
        ASSERT_GT(held[12],64);
        std::string error;
        ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(8,2)+"25,90\n22,127\n19,64\n",1,error))<<error;
        ASSERT_TRUE(processor->enqueueMidi(0,144,72,110));
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        for(int slot=0;slot<8;++slot)
        {
            std::array<int,13> envelope{};
            std::array<uint32_t,9> phase{};
            ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,slot,envelope));
            ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,slot,phase));
            EXPECT_NE(phase[0],0u)<<slot;
            if(slot<initial)
            {
                EXPECT_EQ(envelope[12],held[12]+64)<<slot;
                EXPECT_EQ(envelope[8],held[8])<<slot;
            }
            else
            {
                if(chord && slot<initial*3)EXPECT_GE(envelope[12],64)<<slot;
                else EXPECT_EQ(envelope[12],64)<<slot;
                EXPECT_GT(envelope[8],held[8])<<slot;
            }
        }
    }
}

TEST(PerformanceBehavior, ReturningFromMonoDoesNotResumeRelinquishedPolyphonicNotes)
{
    auto processor=hostvalidation::processor();
    hostvalidation::load(*processor,hostvalidation::patch(4));processor->prepare(48000,64);
    for(int note:{48,60,67})ASSERT_TRUE(processor->enqueueMidi(0,144,note,100));
    std::array<float,64> left{},right{};
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    std::array<uint32_t,9> paused{},actual{};
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,8,paused));
    std::string error;
    ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(8,2),1,error))<<error;
    ASSERT_TRUE(processor->enqueueMidi(0,144,72,110));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,8,actual));
    EXPECT_EQ(actual,paused);
    ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(4),0,error))<<error;
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,8,actual));
    EXPECT_EQ(actual,paused);
    ASSERT_TRUE(processor->enqueueMidi(0,144,55,100));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,8,actual));
    EXPECT_NE(actual[0],paused[0]);
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,12,actual));
    EXPECT_EQ(actual[0],0u);
}

TEST(PerformanceBehavior, StateRestoreRetainsTheReleaseFromThePrecedingMonoGroupBoundary)
{
    auto processor=hostvalidation::processor();
    const auto controls=std::string("19,64\n22,127\n28,90\n");
    hostvalidation::load(*processor,hostvalidation::patch(4,2)+controls);
    processor->prepare(48000,64);
    ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
    std::array<float,64> left{},right{};
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    const auto saved=processor->saveState();
    std::string error;
    ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(2)+controls,1,error))<<error;
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(processor->tryRestoreState(saved.data(),static_cast<int>(saved.size())));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    for(int slot=0;slot<4;++slot)
    {
        std::array<int,13> envelope{};
        ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,slot,envelope));
        const auto expected=slot<2 ? synth1x::dsp::AmplitudeEnvelope::Phase::Sustain
                                  : synth1x::dsp::AmplitudeEnvelope::Phase::Release;
        EXPECT_EQ(envelope[10],static_cast<int>(expected))<<slot;
    }
    // A later legato key continues held cores and starts the released lanes.
    ASSERT_TRUE(processor->enqueueMidi(0,144,67,110));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    std::array<int,13> held{},restarted{};
    ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,0,held));
    ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,restarted));
    EXPECT_GT(restarted[8],held[8]);
    EXPECT_EQ(restarted[10],static_cast<int>(synth1x::dsp::AmplitudeEnvelope::Phase::Sustain));
}

TEST(PerformanceBehavior, PedalUpReselectsTheNewestHeldKeyAfterPolyToMonoRecall)
{
    auto processor=hostvalidation::processor();
    hostvalidation::load(*processor,hostvalidation::patch(4,2));processor->prepare(48000,64);
    ASSERT_TRUE(processor->enqueueMidi(0,144,72,100));
    ASSERT_TRUE(processor->enqueueMidi(0,176,64,127));
    std::array<float,64> left{},right{};
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    const auto saved=processor->saveState();
    std::string error;
    ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(2),1,error))<<error;
    ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(processor->tryRestoreState(saved.data(),static_cast<int>(saved.size())));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    ASSERT_TRUE(processor->enqueueMidi(0,176,64,0));
    ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
    auto reference=hostvalidation::processor();
    hostvalidation::load(*reference,hostvalidation::patch(4,2));reference->prepare(48000,64);
    ASSERT_TRUE(reference->enqueueMidi(0,144,60,100));
    ASSERT_TRUE(reference->process(left.data(),right.data(),64,120));
    std::array<uint32_t,9> actual{},expected{};
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,0,actual));
    ASSERT_TRUE(synth1x::readPhysicalCoreWords(*reference,0,expected));
    EXPECT_EQ(actual[2],expected[2]);EXPECT_EQ(actual[3],expected[3]);
}

TEST(PerformanceBehavior, IdleLanesFreezeAndLeaveTheSurvivingVoiceBeforeReuse)
{
    for(int factor:{1,4})for(bool polyReuse:{false,true})
    {
        auto processor=hostvalidation::processor();
        const auto controls=std::string("19,64\n22,127\n28,5\n91,0\n");
        hostvalidation::load(*processor,hostvalidation::patch(4,2)+controls);
        ASSERT_TRUE(processor->setOversamplingFactor(factor));processor->prepare(48000,64);
        ASSERT_TRUE(processor->enqueueMidi(0,144,60,100));
        std::array<float,64> left{},right{};
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        const auto saved=processor->saveState();std::string error;
        ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(2)+controls,1,error))<<error;
        ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(processor->tryRestoreState(saved.data(),static_cast<int>(saved.size())));
        std::array<int,13> envelope{};
        for(int block=0;block<512;++block)
        {
            ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
            ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,envelope));
            if(envelope[10]==static_cast<int>(synth1x::dsp::AmplitudeEnvelope::Phase::Idle))break;
        }
        ASSERT_EQ(envelope[10],static_cast<int>(synth1x::dsp::AmplitudeEnvelope::Phase::Idle));
        std::array<uint32_t,9> idle{},held{},actual{};
        std::array<uint32_t,22> memory{},actualMemory{};
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,idle));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,0,held));
        ASSERT_TRUE(synth1x::readPhysicalCoreFloatWords(*processor,2,memory));
        for(int block=0;block<16;++block)ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));EXPECT_EQ(actual,idle);
        ASSERT_TRUE(synth1x::readPhysicalCoreFloatWords(*processor,2,actualMemory));EXPECT_EQ(actualMemory,memory);
        ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,0,actual));EXPECT_NE(actual[0],held[0]);
        if(polyReuse)
        {
            ASSERT_TRUE(processor->loadProgram(hostvalidation::patch(4)+controls,0,error))<<error;
            ASSERT_TRUE(processor->enqueueMidi(0,144,67,110));
            ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
            std::array<int,32> owners{};
            for(size_t voice=0;voice<32;++voice)for(size_t lane=0;lane<8;++lane)
            {
                std::array<uint32_t,16> words{};
                if(synth1x::readRenderingCoreWords(*processor,voice,lane,words) && words[0])
                {ASSERT_LT(words[15],owners.size());++owners[words[15]];}
            }
            for(int slot=0;slot<6;++slot)EXPECT_EQ(owners[slot],1)<<slot;
        }
        else
        {
            ASSERT_TRUE(processor->enqueueMidi(0,144,67,110));
            ASSERT_TRUE(processor->process(left.data(),right.data(),64,120));
            ASSERT_TRUE(synth1x::readPhysicalCoreWords(*processor,2,actual));EXPECT_NE(actual[0],idle[0]);
            std::array<int,13> continuing{},restarted{};
            ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,0,continuing));
            ASSERT_TRUE(synth1x::readPhysicalCoreEnvelopeWords(*processor,2,restarted));
            EXPECT_GT(restarted[8],continuing[8]);
        }
    }
}

TEST(PerformanceBehavior, PolyphonicUnisonReusesPhysicalSlotsWithinOneTimestamp)
{
    // Each row starts from an empty pool. Key numbers are in MIDI delivery order.
    struct Case
    {
        int unison, budget;
        std::vector<int> keys, expectedSlots;
    };
    for(const Case& row : std::vector<Case>{
        {2,4,{48,50,52,53,55},{52,52,50,50}},
        {3,5,{60,64,67},{64,60,60,60,64}},
        {8,5,{60,64,67},{60,60,60,60,60}},
        {8,16,{60,64,67},{60,60,60,60,60,60,60,60,64,64,64,64,64,64,64,64}},
        {2,5,{60,64},{64,64,60,60,-1}},
    })
    for(int frames:{64,127})
    {
        SCOPED_TRACE(::testing::Message()<<row.unison<<" / "<<row.budget<<" / "<<frames);
        auto processor=hostvalidation::processor();
        hostvalidation::load(*processor,hostvalidation::patch(row.unison)+"94,"+std::to_string(row.budget)+"\n");
        processor->prepare(48000,frames);
        for(int key:row.keys)ASSERT_TRUE(processor->enqueueMidi(13,144,key,100));
        std::vector<float> left(frames),right(frames);
        ASSERT_TRUE(processor->process(left.data(),right.data(),frames,120));
        std::vector<int> actual(row.budget,-1);
        for(int voice=0;voice<32;++voice)for(int lane=0;lane<8;++lane)
        {
            std::array<uint32_t,16> words{};
            if(synth1x::readRenderingCoreWords(*processor,voice,lane,words) && words[0])
            {
                const auto slot=words[15];
                ASSERT_LT(slot,actual.size());
                EXPECT_EQ(actual[slot],-1);
                actual[slot]=static_cast<int>(words[1]);
            }
        }
        EXPECT_EQ(actual,row.expectedSlots);
    }
}

TEST(PerformanceBehavior, FirstPolyToMonoEntryReselectsHeldKeyOnNoteOffAndPedalUp)
{
    for(int mode:{1,2})for(bool pedal:{false,true})for(bool restore:{false,true})
    {
        SCOPED_TRACE(::testing::Message()<<mode<<" / pedal="<<pedal<<" / restore="<<restore);
        auto p=hostvalidation::processor();hostvalidation::load(*p,hostvalidation::patch());p->prepare(48000,64);
        if(pedal)ASSERT_TRUE(p->enqueueMidi(0,176,64,127));
        ASSERT_TRUE(p->enqueueMidi(0,144,60,100));ASSERT_TRUE(p->enqueueMidi(0,144,67,100));
        std::array<float,64> left{},right{};
        ASSERT_TRUE(p->process(left.data(),right.data(),64,120));
        const auto mono=hostvalidation::patch(1,mode);
        if(restore)
        {
            auto saved=hostvalidation::processor();hostvalidation::load(*saved,mono);
            const auto state=saved->saveState();
            ASSERT_TRUE(p->tryRestoreState(state.data(),static_cast<int>(state.size())));
        }
        else {std::string error;ASSERT_TRUE(p->loadProgram(mono,1,error))<<error;}
        ASSERT_TRUE(p->process(left.data(),right.data(),64,120));
        ASSERT_TRUE(p->enqueueMidi(0,128,67,0));ASSERT_TRUE(p->process(left.data(),right.data(),64,120));
        if(pedal){ASSERT_TRUE(p->enqueueMidi(0,176,64,0));ASSERT_TRUE(p->process(left.data(),right.data(),64,120));}
        std::set<int> notes;
        for(int voice=0;voice<32;++voice)
        {
            std::array<uint32_t,16> words{};
            if(synth1x::readRenderingCoreWords(*p,voice,0,words)&&words[0])notes.insert(static_cast<int>(words[1]));
        }
        EXPECT_EQ(notes,(std::set<int>{60}));
    }
}
