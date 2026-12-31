#include "host/PatchComparison.h"
#include "host/PatchCatalog.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
using namespace synth1x::host;
namespace
{
CatalogPatch entry(const std::string& name, int cutoff)
{
    CatalogPatch result;
    result.id = "bank/" + name;
    result.patch.name = name;
    result.patch.text = name + "\nver=113\n19," + std::to_string(cutoff) + "\n";
    return result;
}
void load(ProcessorBridge& p,PresetBrowserState& b,const std::string& name,int cutoff)
{
    const auto patch = entry(name, cutoff);
    std::string error;
    ASSERT_TRUE(p.loadProgram(patch.patch.text, 7, error, name)) << error;
    b.selectedId = patch.id;
    b.patchName = name;
    b.capture(p);
}
void applyRename(PatchComparison& comparison, ProcessorBridge& processor, PresetBrowserState& view,
                 const CatalogPatch& before, const CatalogPatch& after)
{
    comparison.renameLibraryPatch(processor, before, after);
    // The editor updates the active browser separately from the A/B slots.
    view.selectedId = after.id;
    view.patchName = after.patch.name;
}
uint32_t word(const std::vector<uint8_t>& bytes,std::size_t offset)
{
    uint32_t result=0;for(int i=0;i<4;++i)result|=uint32_t(bytes.at(offset+i))<<(8*i);return result;
}
std::size_t comparisonOffset(const std::vector<uint8_t>& bytes)
{
    const auto end=12+word(bytes,8);return end+4+word(bytes,end);
}
}
TEST(PatchComparison, BrowsingAndEditingBothSlotsPreservesExactSourceAndSharedFilters)
{
    ProcessorBridge p;PresetBrowserState view;load(p,view,"基準 Pad",100);
    view.query="pad";view.bankId="Bank.zip/Pads";view.selectedTags={"Warm"};view.favoritesOnly=true;view.page=2;view.scroll=3;
    PatchComparison comparison;comparison.reset(p,view);
    p.setNormalizedValue(19,.4321);ASSERT_TRUE(p.setMidiDestination(0,-1));
    const auto a=p.saveState();const auto baselineA=view.baseline;
    ASSERT_TRUE(comparison.select(1,p,view));
    EXPECT_EQ(comparison.other().state,a);
    load(p,view,"Candidate lead",37);p.setNormalizedValue(3,.314159);
    const auto b=p.saveState();
    ASSERT_TRUE(comparison.select(0,p,view));
    EXPECT_EQ(p.saveState(),a);EXPECT_EQ(p.midiDestination(0),-1);
    EXPECT_EQ(view.patchName,"基準 Pad");EXPECT_EQ(view.selectedId,"bank/基準 Pad");
    EXPECT_EQ(view.baseline,baselineA);EXPECT_TRUE(view.modified(p));
    EXPECT_EQ(view.query,"pad");EXPECT_EQ(view.bankId,"Bank.zip/Pads");EXPECT_TRUE(view.favoritesOnly);
    EXPECT_EQ(view.selectedTags,(std::vector<std::string>{"Warm"}));EXPECT_EQ(view.page,2);EXPECT_EQ(view.scroll,3);
    ASSERT_TRUE(comparison.select(1,p,view));EXPECT_EQ(p.saveState(),b);EXPECT_TRUE(view.modified(p));
    EXPECT_EQ(view.patchName,"Candidate lead");
    p.setOversamplingFactor(8);
    ASSERT_TRUE(comparison.select(0,p,view));EXPECT_EQ(p.oversamplingFactor(),8);
    ASSERT_TRUE(comparison.select(1,p,view));EXPECT_EQ(p.oversamplingFactor(),8);
}
TEST(PatchComparison, CopiesWorkInBothDirectionsWithoutChangingTheSelectedSide)
{
    ProcessorBridge p;PresetBrowserState view;load(p,view,"A",120);
    PatchComparison comparison;comparison.reset(p,view);
    ASSERT_TRUE(comparison.select(1,p,view));load(p,view,"B",10);
    const auto b=p.saveState();
    ASSERT_TRUE(comparison.copyFrom(1,p,view));EXPECT_EQ(p.saveState(),b);EXPECT_EQ(comparison.activeSlot(),1);
    ASSERT_TRUE(comparison.select(0,p,view));EXPECT_EQ(p.saveState(),b);EXPECT_EQ(view.patchName,"B");
    p.setNormalizedValue(19,.125);const auto edit=p.saveState();
    ASSERT_TRUE(comparison.select(1,p,view));
    ASSERT_TRUE(comparison.copyFrom(0,p,view));EXPECT_EQ(p.saveState(),edit);EXPECT_EQ(comparison.activeSlot(),1);
    EXPECT_TRUE(view.modified(p));EXPECT_EQ(comparison.other().identity.baseline,view.baseline);
    EXPECT_FALSE(comparison.select(2,p,view));EXPECT_FALSE(comparison.copyFrom(-1,p,view));EXPECT_EQ(p.saveState(),edit);
}
TEST(PatchComparison, SessionRecallRetainsBothSoundsBaselinesAndSelectionWithoutFiles)
{
    ProcessorBridge p;PresetBrowserState view;load(p,view,"Reference",112);
    PatchComparison comparison;comparison.reset(p,view);
    p.setNormalizedValue(19,.371);const auto a=p.saveState();
    ASSERT_TRUE(comparison.select(1,p,view));load(p,view,"Candidate",21);
    p.setNormalizedValue(3,.401);const auto b=p.saveState();view.query="common search";
    const auto saved=savePresetSession(p,view,&comparison);
    ProcessorBridge recalled;PresetBrowserState browser;PatchComparison restored;
    ASSERT_EQ(restorePresetSession(saved.data(),saved.size(),recalled,browser,&restored),saved.size());
    EXPECT_EQ(restored.activeSlot(),1);EXPECT_EQ(recalled.saveState(),b);EXPECT_TRUE(browser.modified(recalled));
    EXPECT_EQ(restored.other().state,a);
    EXPECT_EQ(savePresetSession(recalled,browser,&restored),saved);
    ASSERT_TRUE(restored.select(0,recalled,browser));EXPECT_EQ(recalled.saveState(),a);
    EXPECT_EQ(browser.query,"common search");EXPECT_TRUE(browser.modified(recalled));EXPECT_EQ(browser.patchName,"Reference");
    // Older sessions initialize both sides from their single sounding patch.
    const auto legacy=savePresetSession(p,view);
    ASSERT_EQ(restorePresetSession(legacy.data(),legacy.size(),recalled,browser,&restored),legacy.size());
    EXPECT_EQ(restored.activeSlot(),0);EXPECT_EQ(restored.other().state,b);
    ASSERT_TRUE(restored.select(1,recalled,browser));EXPECT_EQ(recalled.saveState(),b);
}
TEST(PatchComparison, InvalidInactivePayloadAndSelectionRejectTheWholeRecall)
{
    ProcessorBridge p;PresetBrowserState view;load(p,view,"Reference",100);
    PatchComparison comparison;comparison.reset(p,view);ASSERT_TRUE(comparison.select(1,p,view));load(p,view,"Candidate",20);
    const auto saved=savePresetSession(p,view,&comparison);const auto offset=comparisonOffset(saved);
    const auto before=p.saveState(),other=comparison.other().state;const auto browser=view.serialize();
    auto truncated=saved;truncated.pop_back();
    auto badSound=saved;badSound.at(offset+8+12)=0;
    auto badView=saved;
    const std::string document(saved.begin(),saved.end());
    const auto baseline=document.find("<baseline>",offset+8);ASSERT_NE(baseline,std::string::npos);
    badView.at(baseline+10)='x';
    auto badSlot=saved;badSlot.at(offset)=2;
    auto nested=saved;nested.at(offset+8+4)=3;
    for(const auto& bad:{truncated,badSound,badView,badSlot,nested}) {
        EXPECT_EQ(restorePresetSession(bad.data(),bad.size(),p,view,&comparison),-1);
        EXPECT_EQ(p.saveState(),before);EXPECT_EQ(view.serialize(),browser);
        EXPECT_EQ(comparison.activeSlot(),1);EXPECT_EQ(comparison.other().state,other);
        EXPECT_EQ(restorePresetSession(bad.data(),bad.size(),p,view),-1);EXPECT_EQ(p.saveState(),before);
    }
}

TEST(PatchComparison, DisabledMidiDestinationsRoundTripInBothSlotsAndLegacySessions)
{
    ProcessorBridge source, recalled;
    PresetBrowserState view, browser;
    PatchComparison comparison, restored;
    ASSERT_TRUE(source.setMidiDestination(0,-1));
    view.capture(source);
    comparison.reset(source,view);
    ASSERT_TRUE(source.setMidiDestination(1,-1));
    view.capture(source);
    for (bool dual : {false,true})
    {
        auto saved=savePresetSession(source,view,dual ? &comparison : nullptr);
        ASSERT_EQ(restorePresetSession(saved.data(),saved.size(),recalled,browser,&restored),saved.size());
        EXPECT_EQ(browser.baseline,view.baseline);
        EXPECT_FALSE(browser.modified(recalled));
        ASSERT_TRUE(restored.select(1,recalled,browser));
        EXPECT_FALSE(browser.modified(recalled));
        EXPECT_EQ(browser.baseline,dual ? comparison.other().identity.baseline : view.baseline);
    }
    view.baseline[87]=-0.5;
    EXPECT_FALSE(PresetBrowserState::deserialize(view.serialize(),browser));
    view.capture(source);
    view.baseline[86]=view.baseline[87];
    EXPECT_FALSE(PresetBrowserState::deserialize(view.serialize(),browser));
}

TEST(PatchComparison, EscapedPatchTextCanExceedTheSourceLimitInEitherSlot)
{
    ProcessorBridge source,recalled;
    PresetBrowserState view,browser;
    PatchComparison comparison,restored;
    std::string error;
    const std::string text="Large\nver=113\n19,50\n"+std::string(900000,'\n');
    ASSERT_TRUE(source.loadPatch(text,error))<<error;
    view.capture(source);
    comparison.reset(source,view);
    const auto saved=savePresetSession(source,view,&comparison);
    ASSERT_GT(source.saveState().size(),4u*1024*1024);
    ASSERT_EQ(restorePresetSession(saved.data(),saved.size(),recalled,browser,&restored),saved.size());
    EXPECT_EQ(recalled.saveState(),source.saveState());
    ASSERT_TRUE(restored.select(1,recalled,browser));
    EXPECT_EQ(recalled.saveState(),source.saveState());
    EXPECT_FALSE(source.loadPatch(text+'\0'+"ignored",error));
    auto malformed=source.saveState();
    malformed[malformed.size()-2]=0;
    EXPECT_FALSE(recalled.tryRestoreState(malformed.data(),malformed.size()));
    EXPECT_FALSE(PresetBrowserState::deserialize(view.serialize()+'\0'+"ignored",browser));
}

TEST(PatchComparison, XmlConversionRemapsOnlyTheLibraryReference)
{
    ProcessorBridge processor;
    PresetBrowserState view;
    load(processor, view, "Pad", 88);
    PatchComparison comparison;
    comparison.reset(processor, view);
    auto before = comparison.other();
    comparison.remapLibraryId("unrelated", "other");
    EXPECT_EQ(comparison.other().identity.selectedId, view.selectedId);
    comparison.remapLibraryId(view.selectedId, "new.sy1x");
    EXPECT_EQ(comparison.other().identity.selectedId, "new.sy1x");
    EXPECT_EQ(comparison.other().state, before.state);
    EXPECT_EQ(comparison.other().identity.baseline, before.identity.baseline);
}

TEST(PatchComparison, RenamePreservesSeparateEditsAndBaselinesAcrossSessionRecall)
{
    const auto before = entry("Pad", 88), after = entry("Air & Pad", 88);
    ProcessorBridge processor;
    PresetBrowserState view;
    load(processor, view, "Pad", 88);
    PatchComparison comparison;
    comparison.reset(processor, view);
    const auto baselineA = view.baseline;
    processor.setNormalizedValue(19, .15);
    const auto editA = processor.normalizedValue(19);
    ASSERT_TRUE(comparison.select(1, processor, view));
    processor.setNormalizedValue(19, .55);
    view.capture(processor);
    const auto baselineB = view.baseline;
    processor.setNormalizedValue(19, .81);
    const auto editB = processor.normalizedValue(19);

    applyRename(comparison, processor, view, before, after);
    EXPECT_EQ(processor.currentPatchName(), after.patch.name);
    EXPECT_TRUE(processor.loadedPatchMatches(after.patch.text));
    EXPECT_EQ(processor.normalizedValue(19), editB);
    EXPECT_EQ(comparison.other().identity.selectedId, after.id);
    EXPECT_EQ(comparison.other().identity.patchName, after.patch.name);

    const auto saved = savePresetSession(processor, view, &comparison);
    ProcessorBridge recalled;
    PresetBrowserState browser;
    PatchComparison restored;
    ASSERT_EQ(restorePresetSession(saved.data(), saved.size(), recalled, browser, &restored), saved.size());
    EXPECT_EQ(restored.activeSlot(), 1);
    for (int slot : {1, 0})
    {
        ASSERT_TRUE(restored.select(slot, recalled, browser));
        EXPECT_EQ(browser.selectedId, after.id);
        EXPECT_EQ(browser.patchName, after.patch.name);
        EXPECT_EQ(recalled.currentPatchName(), after.patch.name);
        EXPECT_EQ(recalled.currentProgram(), 7);
        EXPECT_TRUE(recalled.loadedPatchMatches(after.patch.text));
        EXPECT_EQ(browser.baseline, slot == 0 ? baselineA : baselineB);
        EXPECT_EQ(recalled.normalizedValue(19), slot == 0 ? editA : editB);
        EXPECT_TRUE(browser.modified(recalled));
    }
}

TEST(PatchComparison, RenameRetainsAnOlderProjectSourceForBothSlots)
{
    ProcessorBridge processor;
    PresetBrowserState view;
    load(processor, view, "Pad", 61);
    PatchComparison comparison;
    comparison.reset(processor, view);
    applyRename(comparison, processor, view, entry("Pad", 88), entry("Air", 88));
    for (int slot : {0, 1})
    {
        ASSERT_TRUE(comparison.select(slot, processor, view));
        EXPECT_EQ(processor.currentPatchName(), "Air");
        EXPECT_TRUE(processor.loadedPatchMatches(entry("Pad", 61).patch.text));
        EXPECT_FALSE(view.modified(processor));
    }
}

TEST(PatchComparison, RenameLeavesAnotherLibraryEntryAndHeldAudioUntouched)
{
    ProcessorBridge processor, reference;
    PresetBrowserState view;
    for (auto* bridge : {&processor, &reference})
    {
        load(*bridge, view, "Pad", 88);
        bridge->prepare(48000, 256);
        ASSERT_TRUE(bridge->enqueueMidi(0, 0x90, 60, 100));
    }
    const auto before = entry("Pad", 88);
    // Identical source text under a different library ID must stay independent.
    view.selectedId = "another/Pad";
    PatchComparison comparison;
    comparison.reset(processor, view);
    const auto other = comparison.other();
    view.selectedId = before.id;
    std::array<float, 256> left{}, right{}, refLeft{}, refRight{};
    for (int block = 0; block < 8; ++block)
    {
        if (block == 4) applyRename(comparison, processor, view, before, entry("Air", 88));
        ASSERT_TRUE(processor.process(left.data(), right.data(), 256, 120));
        ASSERT_TRUE(reference.process(refLeft.data(), refRight.data(), 256, 120));
        ASSERT_EQ(left, refLeft) << block;
        ASSERT_EQ(right, refRight) << block;
    }
    EXPECT_TRUE(std::any_of(left.begin(), left.end(), [](float sample) { return sample != 0.f; }));
    EXPECT_EQ(comparison.other().identity.serialize(), other.identity.serialize());
    EXPECT_EQ(comparison.other().state, other.state);
}
