#include <gtest/gtest.h>
#include "editor/EditorLayout.h"
#include "editor/EditorPages.h"
#include "editor/EditorValueDisplay.h"
#include "editor/EditorPresetDisplay.h"
#include "editor/EditorBankMenu.h"
#include "editor/EditorTextFit.h"
#include "editor/EditorLibraryColumns.h"
#include "patch/Synth1SourceRange.h"
#include <Synth1PatchIo.h>
#include <Synth1ParameterDescriptor.h>
#include <array>
#include <map>
#include <set>

using namespace synth1x::editor;
TEST(EditorLayout, PresetDisplaySeparatesTitleAndBankAndPreservesEditMarker)
{
    const auto display=editorPresetDisplay("Warm Pad","User Bank",true);
    EXPECT_EQ(display.title,"Warm Pad *");EXPECT_EQ(display.detail,"User Bank");
    EXPECT_EQ(display.tooltip(),"Warm Pad *\nUser Bank");
    const auto init=editorPresetDisplay("Init","",false);
    EXPECT_EQ(init.title,"Init");EXPECT_TRUE(init.detail.empty());EXPECT_EQ(init.tooltip(),"Init");
    const auto utf8=editorPresetDisplay("同名パッチ","バンク A",false);
    EXPECT_EQ(utf8.title,"同名パッチ");EXPECT_EQ(utf8.detail,"バンク A");
    EXPECT_EQ(editorPresetDisplay("Pad","Bank A",false).title,
              editorPresetDisplay("Pad","Bank B",false).title);
    EXPECT_NE(editorPresetDisplay("Pad","Bank A",false).detail,
              editorPresetDisplay("Pad","Bank B",false).detail);
}

namespace
{
bool overlaps(const EditorBounds& a,const EditorBounds& b)
{
    return a.x<b.x+b.width && b.x<a.x+a.width && a.y<b.y+b.height && b.y<a.y+a.height;
}
}

TEST(EditorLayout, FooterKeepsMessagesClearOfPaletteQualityAndKeyboard)
{
    EXPECT_LT(editorStatusBounds.x+editorStatusBounds.width,editorPaletteBounds.x);
    EXPECT_LT(editorPaletteBounds.x+editorPaletteBounds.width,editorOversamplingBounds.x);
    EXPECT_LT(editorOversamplingBounds.x+editorOversamplingBounds.width,editorKeyboardToggleBounds.x);
    EXPECT_EQ(editorPaletteBounds.y,editorKeyboardToggleBounds.y);
}

TEST(EditorLayout, SoundControlsAreExposedOnceAndSerializedMetadataStaysHidden)
{
    std::array<int,128> seen{};
    ++seen[editorPanControl.parameter];
    for (const auto& panel:editorPanels())
        for (const auto& control:panel.controls)
        { ASSERT_GE(control.parameter,0); ASSERT_LT(control.parameter,99); ++seen[control.parameter]; }
    for (std::size_t section=5;section<editorPages().size();++section)
        for (int index:editorPages()[section].parameters) ++seen[index];
    for (int index=0;index<128;++index) { SCOPED_TRACE(index); EXPECT_EQ(seen[index],index<99 ? 1 : 0); }
    ASSERT_EQ(editorViews.size(),3u);
    EXPECT_STREQ(editorViews[0],"Synth");EXPECT_STREQ(editorViews[1],"MIDI");
    EXPECT_STREQ(editorViews[editorLibraryView],"Library");
    for (int index : {40,50,51,86,87,88,89})
        for (const auto& panel:editorPanels())
            for (const auto& control:panel.controls) EXPECT_NE(control.parameter,index);
}

TEST(EditorLayout, ControlsFitWithoutCollidingWithPanelsOrTheBrowserAndKeyboard)
{
    const auto& panels=editorPanels();
    for (std::size_t p=0;p<panels.size();++p)
    {
        const auto& panel=panels[p]; SCOPED_TRACE(panel.title);
        ASSERT_FALSE(panel.controls.empty()); ASSERT_GT(panel.columns,0);
        for(const auto& group:editorPanelGroups(panel)) {
            EXPECT_GE(group.x,panel.bounds.x+4);EXPECT_GE(group.y,panel.bounds.y+32);
            EXPECT_LE(group.x+group.width,panel.bounds.x+panel.bounds.width-4);
            EXPECT_LE(group.y+group.height,panel.bounds.y+panel.bounds.height-4);
        }
        if(std::string(panel.title)=="DELAY")
        {
            EXPECT_GE(editorDelayTimingBounds.x,panel.bounds.x+8);
            EXPECT_GE(editorDelayTimingBounds.y,panel.bounds.y+38);
            EXPECT_LE(editorDelayTimingBounds.x+editorDelayTimingBounds.width,panel.bounds.x+panel.bounds.width-8);
            EXPECT_LE(editorDelayTimingBounds.y+editorDelayTimingBounds.height,panel.bounds.y+panel.bounds.height-6);
        }
        for(const auto& divider:editorPanelDividers(panel))
        {
            EXPECT_GE(divider.width,1); EXPECT_GE(divider.height,1);
            EXPECT_GE(divider.x,panel.bounds.x+8); EXPECT_GE(divider.y,panel.bounds.y+38);
            EXPECT_LE(divider.x+divider.width,panel.bounds.x+panel.bounds.width-8);
            EXPECT_LE(divider.y+divider.height,panel.bounds.y+panel.bounds.height-6);
        }
        EXPECT_GE(panel.bounds.x,20); EXPECT_GE(panel.bounds.y,124);
        EXPECT_LE(panel.bounds.x+panel.bounds.width,1260); EXPECT_LE(panel.bounds.y+panel.bounds.height,790);
        for (std::size_t next=p+1;next<panels.size();++next) EXPECT_FALSE(overlaps(panel.bounds,panels[next].bounds));
        for (std::size_t cell=0;cell<panel.controls.size();++cell)
        {
            SCOPED_TRACE(panel.controls[cell].parameter);
            const auto bounds=editorControlBounds(panel,cell);
            EXPECT_FALSE(overlaps(bounds,editorDelayTimingBounds));
            EXPECT_GE(bounds.width,50); EXPECT_GE(bounds.height,44);
            EXPECT_GE(bounds.x,panel.bounds.x); EXPECT_GE(bounds.y,panel.bounds.y+38);
            EXPECT_LE(bounds.x+bounds.width,panel.bounds.x+panel.bounds.width);
            EXPECT_LE(bounds.y+bounds.height,panel.bounds.y+panel.bounds.height);
            for (std::size_t next=cell+1;next<panel.controls.size();++next)
                EXPECT_FALSE(overlaps(bounds,editorControlBounds(panel,next)));
        }
    }
}

TEST(EditorLayout, ChoiceLabelsFollowCanonicalPatchWaveformAndFilterCodecs)
{
    const std::map<std::string,Synth1OscillatorWaveform> waves {
        {"Sine",Synth1OscillatorWaveform::sine},{"Saw",Synth1OscillatorWaveform::saw},
        {"Pulse",Synth1OscillatorWaveform::pulse},{"Triangle",Synth1OscillatorWaveform::triangle},
        {"Noise",Synth1OscillatorWaveform::noise}
    };
    for (int index : {0,1})
        for (const auto& choice:editorChoices(index))
        {
            const auto model=importSynth1Patch(Synth1PatchDocument::makeParsed("GUI",113,{{index,choice.value}}));
            const auto actual=index==0 ? model.oscillators.osc1.shape : model.oscillators.osc2.shape;
            ASSERT_TRUE(actual.has_value()); EXPECT_EQ(*actual,waves.at(choice.label));
        }
    const std::map<std::string,Synth1FilterType> filters {
        {"LP12",Synth1FilterType::lp12},{"LP24",Synth1FilterType::lp24},{"HP12",Synth1FilterType::hp12},
        {"BP12",Synth1FilterType::bp12},{"Diode",Synth1FilterType::diode}
    };
    for (const auto& choice:editorChoices(14))
    {
        const auto model=importSynth1Patch(Synth1PatchDocument::makeParsed("GUI",113,{{14,choice.value}}));
        ASSERT_TRUE(model.filter.type.has_value()); EXPECT_EQ(*model.filter.type,filters.at(choice.label));
    }
}

TEST(EditorLayout, MidiMenusRetainNativeOrderAndRoundTripSy1Words)
{
    constexpr std::array sourceWords {
        45057,45058,45059,45060,45061,45062,45063,45064,45065,45066,45067,53248,57344
    };
    constexpr std::array destinationWords {
        -1,76,45,95,2,12,13,11,5,8,91,15,16,17,18,19,20,21,23,22,25,26,27,28,29,
        79,80,81,61,62,63,60,90,35,83,36,98,37,52,53,54,55,56,39,75,92,84,85,34,
        43,44,48,49
    };
    const auto sources = editorChoices(86);
    const auto destinations = editorChoices(87);
    ASSERT_EQ(sources.size(), sourceWords.size());
    ASSERT_EQ(destinations.size(), destinationWords.size());
    for (std::size_t i = 0; i < destinationWords.size(); ++i) {
        const auto source = i % sourceWords.size();
        ASSERT_EQ(sources[source].value, sourceWords[source]);
        ASSERT_EQ(destinations[i].value, destinationWords[i]);
        const auto patch = importSynth1Patch(Synth1PatchDocument::makeParsed("MIDI route", 113,
            {{86, sources[source].value}, {87, destinations[i].value}}));
        const auto& route = patch.wheelMidi.route1;
        ASSERT_TRUE(route.source.has_value());
        ASSERT_TRUE(route.destination.has_value());
        EXPECT_EQ(static_cast<int>(*route.source), sourceWords[source]);
        EXPECT_EQ(static_cast<int>(*route.destination), destinationWords[i]);
        const auto saved = exportSynth1Patch(patch);
        const auto* savedSource = findSynth1PatchEntryByIndex(saved, 86);
        const auto* savedDestination = findSynth1PatchEntryByIndex(saved, 87);
        ASSERT_NE(savedSource, nullptr);
        ASSERT_NE(savedDestination, nullptr);
        EXPECT_EQ(savedSource->rawValue, sourceWords[source]);
        EXPECT_EQ(savedDestination->rawValue, destinationWords[i]);
    }
    const auto invalid = importSynth1Patch(Synth1PatchDocument::makeParsed("Unknown MIDI words", 113,
        {{86, 45068}, {87, 0}}));
    EXPECT_FALSE(invalid.wheelMidi.route1.source.has_value());
    EXPECT_FALSE(invalid.wheelMidi.route1.destination.has_value());
}

TEST(EditorLayout, ChoicesRetainSourceWordsIncludingNonconsecutiveChorusValues)
{
    for (int index=0;index<128;++index)
    {
        std::set<int> seen;
        for (const auto& choice:editorChoices(index))
        {
            if(!synth1x::isDisabledMidiDestination(index,choice.value))EXPECT_GE(choice.value,synth1x::sourceMinimum(index));
            EXPECT_LE(choice.value,synth1x::sourceMaximum(index));
            EXPECT_TRUE(seen.insert(choice.value).second);
        }
    }
    const auto chorus=editorChoices(64); ASSERT_EQ(chorus.size(),3u);
    EXPECT_EQ(chorus[0].value,1); EXPECT_EQ(chorus[1].value,2); EXPECT_EQ(chorus[2].value,4);
    const auto osc2=editorChoices(1); ASSERT_EQ(osc2.front().value,1);
}

// Verify meaningful units against the synthesis mappings, including tuning's
// neutral band and envelope nominal endpoints. These are display-only values.
TEST(EditorLayout, UnitReadoutsFollowTimingTuningAndEqMappings)
{
    EXPECT_EQ(editorValueDisplay(25,0),"0.50 ms");
    EXPECT_EQ(editorValueDisplay(25,127),"28.00 s");
    EXPECT_EQ(editorValueDisplay(28,0),"10.00 ms");
    EXPECT_EQ(editorValueDisplay(28,127),"60.00 s");
    EXPECT_EQ(editorValueDisplay(128,1),"1.000");
    EXPECT_EQ(editorValueDisplay(128,.321),"0.321");
    EXPECT_EQ(editorValueDisplay(90,64),"C");
    EXPECT_EQ(editorValueDisplay(90,0),"L 100%");
    EXPECT_EQ(editorValueDisplay(90,127),"R 100%");
    EXPECT_EQ(editorValueDisplay(90,32),"L 50%");
    EXPECT_EQ(editorValueDisplay(90,95.5),"R 50%");
    EXPECT_EQ(editorValueDisplay(90,63.5),"L 0.8%");
    EXPECT_EQ(editorValueDisplay(2,0),"-60 st");
    EXPECT_EQ(editorValueDisplay(2,127),"60 st");
    for (int raw=62;raw<=66;++raw) EXPECT_EQ(editorValueDisplay(3,raw),"0 ct");
    EXPECT_EQ(editorValueDisplay(72,67),"1 ct");
    EXPECT_EQ(editorValueDisplay(61,0),"50 Hz");
    EXPECT_EQ(editorValueDisplay(61,127),"16.00 kHz");
    EXPECT_EQ(editorValueDisplay(62,64),"0.0 dB");
    EXPECT_EQ(editorValueDisplay(63,127),"10.00 Q");
    // Cutoff, delay and generic effect dials retain their original scale.
    for (int index:{19,35,79,80})
    { EXPECT_FALSE(editorHasUnit(index)); EXPECT_EQ(editorValueDisplay(index,64),"64"); }
    EXPECT_EQ(editorValueDisplay(19,64.25),"64.25");
    EXPECT_EQ(editorValueDisplay(19,64.0000000001),"64");
    EXPECT_EQ(editorValueDisplay(9,-12.0000000001),"-12");
}

TEST(EditorLayout, BothLfoRatesSwitchBetweenHzAndMusicalPeriods)
{
    constexpr auto synced=EditorValueMode::tempoSync;
    constexpr const char* periods[] {
        "16/1","12/1","9/1","8/1","6/1","9/2","4/1","3/1","9/4","2/1",
        "1/1 D","1/1","7/8","1/2 D","1/2","7/16","1/4 D","1/2 T","1/4","7/32",
        "1/8 D","1/4 T","1/8","1/16 D","1/8 T","1/16","1/16 T","1/32","1/32 T","1/64 T"};
    for(int index:{43,48})
    {
        EXPECT_TRUE(editorHasUnit(index));
        EXPECT_EQ(editorValueDisplay(index,0),"0.083 Hz");
        EXPECT_EQ(editorValueDisplay(index,64),"3.32 Hz");
        EXPECT_EQ(editorValueDisplay(index,127),"125.00 Hz");
        for(int dial=0;dial<=127;++dial)
            EXPECT_EQ(editorValueDisplay(index,dial,synced),periods[dial*30/128]);
        EXPECT_EQ(editorValueDisplay(index,63.49,synced),"1/2");
        EXPECT_EQ(editorValueDisplay(index,63.5,synced),"7/16");
        EXPECT_EQ(editorValueDisplay(index,68.5,synced),"1/4 D");
    }
    EXPECT_EQ(LfoRateDisplay(64,true).cycles,LfoRateDisplay(68,true).cycles);
    EXPECT_LT(LfoRateDisplay(68,true).cycles,LfoRateDisplay(69,true).cycles);
}

TEST(EditorLayout, DecimatorShowsFractionalHoldAndWholeBitsOnlyInDecimatorMode)
{
    constexpr auto mode=EditorValueMode::decimator;
    EXPECT_TRUE(editorHasUnit(79,mode));
    EXPECT_TRUE(editorHasUnit(80,mode));
    EXPECT_EQ(editorValueDisplay(79,0,mode),"1 smp");
    EXPECT_EQ(editorValueDisplay(79,7.75,mode),"8.75 smp");
    EXPECT_EQ(editorValueDisplay(79,64.f/127.f*127.,mode),"65 smp");
    EXPECT_EQ(editorValueDisplay(79,127,mode),"128 smp");
    EXPECT_EQ(editorValueDisplay(80,0,mode),"16 bits");
    EXPECT_EQ(editorValueDisplay(80,7.75,mode),"16 bits");
    EXPECT_EQ(editorValueDisplay(80,8,mode),"15 bits");
    EXPECT_EQ(editorValueDisplay(80,64.f/127.f*127.,mode),"8 bits");
    EXPECT_EQ(editorValueDisplay(80,127,mode),"1 bit");
}

TEST(EditorBankMenu, GroupsParentsAndKeepsOnlyRealBanksSelectable)
{
    const auto tree=editorBankMenu({{"Collection.zip/Analog/Bass","Collection.zip/Analog/Bass"},
        {"Collection.zip/Analog/Lead","Collection.zip/Analog/Lead"},
        {"Collection.zip/Pads","Collection.zip/Pads"},
        {"Collection.zip/Analog","Collection.zip/Analog"},{".","Library root"}});
    ASSERT_EQ(tree.size(),2u);
    const auto& collection=tree[0];EXPECT_EQ(collection.label,"Collection.zip");
    EXPECT_TRUE(collection.bankId.empty());ASSERT_EQ(collection.children.size(),2u);
    const auto& analog=collection.children[0];EXPECT_EQ(analog.label,"Analog");
    EXPECT_EQ(analog.bankId,"Collection.zip/Analog");ASSERT_EQ(analog.children.size(),2u);
    EXPECT_EQ(analog.children[0].bankId,"Collection.zip/Analog/Bass");
    EXPECT_EQ(analog.children[1].label,"Lead");
    EXPECT_EQ(tree[1].bankId,".");
    EXPECT_TRUE(editorBankMenu({}).empty());
    const auto duplicates=editorBankMenu({{"bank-a","Same"},{"bank-b","Same"}});
    ASSERT_EQ(duplicates.size(),2u);EXPECT_NE(duplicates[0].bankId,duplicates[1].bankId);
}

TEST(EditorBankMenu, FlatRowsKeepHierarchyAndSelectableFolderTargets)
{
    const auto rows=editorBankMenuRows(editorBankMenu({{"Set/Pads","Set/Pads"},
        {"Set/Pads/Deep","Set/Pads/Deep"},{"Set/Lead","Set/Lead"}}));
    ASSERT_EQ(rows.size(),6u);
    EXPECT_EQ(rows[0].label,"All banks");EXPECT_TRUE(rows[0].selectable);EXPECT_TRUE(rows[0].bankId.empty());
    EXPECT_EQ(rows[1].label,"Set");EXPECT_FALSE(rows[1].selectable);
    EXPECT_EQ(rows[2].label,"Lead");EXPECT_EQ(rows[2].depth,1);EXPECT_EQ(rows[2].bankId,"Set/Lead");
    EXPECT_EQ(rows[3].label,"Pads");EXPECT_FALSE(rows[3].selectable);
    EXPECT_EQ(rows[4].label,"This folder");EXPECT_TRUE(rows[4].selectable);
    EXPECT_EQ(rows[4].bankId,"Set/Pads");EXPECT_EQ(rows[4].depth,2);
    EXPECT_EQ(rows[5].label,"Deep");EXPECT_EQ(rows[5].depth,2);EXPECT_TRUE(rows[5].selectable);
    const auto empty=editorBankMenuRows({});ASSERT_EQ(empty.size(),1u);EXPECT_TRUE(empty[0].selectable);
}

TEST(EditorLayout, LongLabelsFitColumnsAndKeepUtf8AndBankSuffixes)
{
    const auto measure=[](std::string_view s) {float width=0;for(unsigned char c:s)if((c&0xc0)!=0x80)width+=1;return width;};
    EXPECT_EQ(editorFitText("Short",10,measure),"Short");
    EXPECT_EQ(editorFitText("Long patch title",9,measure),"Long p...");
    EXPECT_EQ(editorFitText("Archive.zip/Folder/Bank",7,measure,true),"...Bank");
    EXPECT_EQ(editorFitText("あいうえお",5,measure),"あいうえお");
    EXPECT_EQ(editorFitText("あいうえお",4,measure),"あ...");
    EXPECT_EQ(editorFitText("あいうえお",4,measure,true),"...お");
    EXPECT_TRUE(editorFitText("Long",2,measure).empty());
    EXPECT_TRUE(editorFitText("Long",0,measure).empty());
}

TEST(EditorLayout, LibraryColumnsLeaveGuttersAndRoomForTags)
{
    const auto desktop=editorLibraryColumns(1240);
    EXPECT_EQ(desktop.nameLeft,50);EXPECT_EQ(desktop.nameRight,355);
    EXPECT_EQ(desktop.bankLeft,370);EXPECT_EQ(desktop.bankRight,700);
    EXPECT_EQ(desktop.tagsLeft,720);
    for(int width : {680,741,960,1240,1609,3800})
    {
        const auto c=editorLibraryColumns(width);
        EXPECT_GE(c.nameRight-c.nameLeft,160);
        EXPECT_LE(c.nameRight+12,c.bankLeft);
        EXPECT_LE(c.bankRight+12,c.tagsLeft);
        EXPECT_GT(c.bankRight-c.bankLeft,c.nameRight-c.nameLeft);
        EXPECT_GE(width-26-c.tagsLeft,200);
    }
}

TEST(EditorLayout, HeaderTagsPreserveManualAutomaticOriginAndCompleteTooltip)
{
    auto display=editorPresetDisplay("Warm Pad","Folder/Bank",true,{"Choice"},{"Pad","Unison"});
    ASSERT_EQ(display.tags.size(),3u);
    EXPECT_EQ(display.tags[0].text,"Choice");EXPECT_FALSE(display.tags[0].automatic);
    EXPECT_EQ(display.tags[1].text,"Pad");EXPECT_TRUE(display.tags[1].automatic);
    EXPECT_EQ(display.tags[2].text,"Unison");EXPECT_TRUE(display.tags[2].automatic);
    EXPECT_EQ(display.tooltip(),"Warm Pad *\nFolder/Bank\nChoice, Pad, Unison");
    display.setTitle("Warm Pad",false);
    EXPECT_EQ(display.tooltip(),"Warm Pad\nFolder/Bank\nChoice, Pad, Unison");
    display.setTitle("Pad *",true);
    display.setTitle("Pad *",false);
    EXPECT_EQ(display.tooltip(),"Pad *\nFolder/Bank\nChoice, Pad, Unison");
    EXPECT_TRUE(editorPresetDisplay("Init","",false).tags.empty());
    EXPECT_EQ(editorPresetDisplay("Owned","",false,{}, {"FM"}).tooltip(),"Owned\nFM");
}

TEST(EditorBankMenu, AdjacentBanksSkipHeadingsAndStopAtEitherEnd)
{
    const auto rows=editorBankMenuRows(editorBankMenu({{"Set/Pads","Pads"},
        {"Set/Pads/Deep","Deep"},{"Set/Lead","Lead"}}));
    EXPECT_FALSE(editorAdjacentBank(rows,"",-1));
    EXPECT_EQ(editorAdjacentBank(rows,"",1),"Set/Lead");
    EXPECT_EQ(editorAdjacentBank(rows,"Set/Lead",-1),"");
    EXPECT_EQ(editorAdjacentBank(rows,"Set/Lead",1),"Set/Pads");
    EXPECT_EQ(editorAdjacentBank(rows,"Set/Pads",1),"Set/Pads/Deep");
    EXPECT_EQ(editorAdjacentBank(rows,"Set/Pads/Deep",-1),"Set/Pads");
    EXPECT_FALSE(editorAdjacentBank(rows,"Set/Pads/Deep",1));
    EXPECT_FALSE(editorAdjacentBank(editorBankMenuRows({}),"",1));
    EXPECT_EQ(editorAdjacentBank(rows,"deleted",1),"Set/Lead");
}

TEST(EditorLayout, MidiRowsGroupSourceSensitivityAndDestinationWithoutOverlaps)
{
    ASSERT_EQ(editorMidiPanels().size(),1u);
    std::set<int> parameters;
    for(const auto& panel:editorMidiPanels())
    {
        ASSERT_EQ(panel.controls.size(),7u);
        for(std::size_t i=0;i<panel.controls.size();++i)
        {
            EXPECT_TRUE(parameters.insert(panel.controls[i].parameter).second);
            const auto b=editorMidiControlBounds(panel,i);
            EXPECT_GE(b.x,panel.bounds.x);
            EXPECT_GE(b.y,panel.bounds.y+38);
            EXPECT_LE(b.x+b.width,panel.bounds.x+panel.bounds.width);
            EXPECT_LE(b.y+b.height,panel.bounds.y+panel.bounds.height);
            for(std::size_t j=i+1;j<panel.controls.size();++j)
                EXPECT_FALSE(overlaps(b,editorMidiControlBounds(panel,j)));
        }
    }
    EXPECT_EQ(parameters,(std::set<int>{40,50,51,86,87,88,89}));
    for(std::size_t i=0;i<editorMidiPanels().size();++i)
        for(std::size_t j=i+1;j<editorMidiPanels().size();++j)
            EXPECT_FALSE(overlaps(editorMidiPanels()[i].bounds,editorMidiPanels()[j].bounds));
    for(int source : {86,88})
    {
        const auto choices=editorChoices(source);
        ASSERT_EQ(choices.size(),13u);
        EXPECT_EQ(choices.front().value,45057);
        EXPECT_EQ(choices.back().value,57344);
    }
    for(int destination : {87,89})
    {
        const auto choices=editorChoices(destination);
        ASSERT_EQ(choices.size(),53u);
        EXPECT_EQ(choices.front().value,-1);
        EXPECT_EQ(choices.front().group,nullptr);
        std::map<std::string,int> groupSizes;
        for(std::size_t i=1;i<choices.size();++i) {
            ASSERT_NE(choices[i].group,nullptr);
            ++groupSizes[choices[i].group];
        }
        EXPECT_LE(groupSizes.size(),12u);
        for(const auto& [group,size]:groupSizes)EXPECT_LE(size,13);
    }
}

TEST(EditorLayout, ComparisonActionsStayCompactBesideTheCurrentSoundDisplay)
{
    const std::array bounds{editorLogoBounds,editorMasterVolumeBounds,editorPanBounds,editorPresetDisplayBounds,editorComparisonBounds,
        editorCopyAToBBounds,editorCopyBToABounds,editorLibrarySummaryBounds,editorDisplayScaleBounds,editorViewBounds};
    for(std::size_t i=0;i<bounds.size();++i) {
        EXPECT_GE(bounds[i].x,0);EXPECT_GE(bounds[i].y,0);
        EXPECT_LE(bounds[i].x+bounds[i].width,1280);EXPECT_LE(bounds[i].y+bounds[i].height,112);
        for(std::size_t j=i+1;j<bounds.size();++j)EXPECT_FALSE(overlaps(bounds[i],bounds[j]));
    }
    EXPECT_GT(editorPresetDisplayBounds.width,editorComparisonBounds.width+editorCopyAToBBounds.width+editorCopyBToABounds.width);
}
