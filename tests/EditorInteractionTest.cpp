#include "editor/EditorResize.h"
#include "editor/MobileEditorLayout.h"
#include "editor/SynthTabLayout.h"
#include "editor/EnvelopePreview.h"
#include "editor/EditorPresetFile.h"
#include "editor/EditorDisplayScale.h"
#include "editor/EditorLibraryScroll.h"
#include "editor/EditorLibraryNavigation.h"
#include "editor/EditorLibraryInteraction.h"
#include "editor/EditorLibraryFilters.h"
#include "editor/EditorLibraryStatus.h"
#include <gtest/gtest.h>
#include "editor/EditorInteraction.h"
#include "editor/EditorValueDisplay.h"
#include "host/ProcessorBridge.h"
#include "SynthEngine.h"
#include "patch/PatchFormat.h"
#include "editor/ParameterPresentation.h"
#include <array>
#include <utility>

using namespace synth1x::editor;

TEST(EditorLibraryStatus, FirstLoadDoesNotAppearEmptyAndFailureIsDistinctFromSuccess)
{
    EditorLibraryStatusInput input;input.busy=true;
    const auto loading=editorLibraryStatus(input);
    EXPECT_EQ(loading.summary,"Loading library...");
    EXPECT_EQ(loading.emptyTitle,"Loading library...");
    EXPECT_NE(loading.emptyDetail.find("automatic tags"),std::string::npos);
    EXPECT_EQ(loading.matches,"Loading library...");
    input.busy=false;
    const auto failed=editorLibraryStatus(input);
    EXPECT_EQ(failed.emptyTitle,"Library unavailable");
    EXPECT_NE(failed.emptyDetail.find("Refresh"),std::string::npos);
    input.ready=true;
    const auto empty=editorLibraryStatus(input);
    EXPECT_EQ(empty.summary,"0 sounds in library");
    EXPECT_EQ(empty.emptyTitle,"Your library is empty.");
    EXPECT_NE(empty.emptyDetail.find("Add..."),std::string::npos);
}

TEST(EditorLibraryStatus, RefreshRetainsKnownSizeAndReturnsToTheMatchingRange)
{
    EditorLibraryStatusInput input;
    input.ready=true;input.sounds=200;input.matches=50;input.offset=12.5;
    EXPECT_EQ(editorLibraryStatus(input).matches,"13 - 30 of 50 sounds");
    input.busy=true;
    const auto updating=editorLibraryStatus(input);
    EXPECT_EQ(updating.summary,"200 sounds / Updating library...");
    EXPECT_EQ(updating.matches,"Updating library...");
    input.busy=false;
    EXPECT_EQ(editorLibraryStatus(input).matches,"13 - 30 of 50 sounds");
    input.matches=0;
    const auto filtered=editorLibraryStatus(input);
    EXPECT_EQ(filtered.emptyTitle,"No matching sounds.");
    EXPECT_EQ(filtered.emptyDetail,"Clear a filter to see more sounds.");
    EXPECT_EQ(filtered.summary,"200 sounds in library");
}

TEST(EditorLibraryStatus, ImportAndSaveActivityEndsWhenTheJobFinishes)
{
    EditorLibraryStatusInput input;input.ready=true;input.busy=true;input.sounds=8;input.matches=8;
    input.operation=LibraryOperation::download;
    const auto downloading=editorLibraryStatus(input);
    EXPECT_EQ(downloading.summary,"8 sounds / Downloading...");
    EXPECT_NE(downloading.emptyDetail.find("Cancel"),std::string::npos);
    input.operation=LibraryOperation::addSounds;
    EXPECT_EQ(editorLibraryStatus(input).matches,"Adding sounds...");
    input.operation=LibraryOperation::saveSound;
    EXPECT_EQ(editorLibraryStatus(input).matches,"Saving sound...");
    input.operation=LibraryOperation::renameSound;
    EXPECT_EQ(editorLibraryStatus(input).matches,"Renaming sound...");
    input.operation=LibraryOperation::exportSound;
    EXPECT_EQ(editorLibraryStatus(input).matches,"Exporting sound...");
    input.busy=false;input.registeredOnly=true;
    EXPECT_EQ(editorLibraryStatus(input).matches,"1 - 8 of 8 sounds");
    EXPECT_EQ(editorLibraryStatus(input).summary,"Registered / 8 sounds in library");
}

namespace
{
using synth1x::host::ProcessorBridge;
void submitSource(ProcessorBridge& processor,int parameter,double source)
{
    if(parameter==87 || parameter==89) {
        ASSERT_TRUE(processor.setMidiDestination((parameter-87)/2,static_cast<int>(source)));return;
    }
    const auto& range=processor.parameter(parameter);
    processor.setNormalizedValue(parameter,(source-range.minimum)/(range.maximum-range.minimum));
}
double sourceValue(ProcessorBridge& processor,int parameter)
{
    if(parameter==87 || parameter==89)return processor.midiDestination((parameter-87)/2);
    const auto& range=processor.parameter(parameter);
    return range.minimum+processor.normalizedValue(parameter)*(range.maximum-range.minimum);
}
}

TEST(EditorInteraction, EveryPopupSelectionWritesItsSourceWordToOnlyTheBoundParameter)
{
    using namespace synth1x::host;
    ProcessorBridge processor;
    for(int parameter=0;parameter<99;++parameter)
    {
        const auto choices=editorChoices(parameter);
        for(int selection=0;selection<static_cast<int>(choices.size());++selection)
        {
            SCOPED_TRACE(parameter);
            SCOPED_TRACE(selection);
            std::array<double,129> before{};
            for(int i=0;i<129;++i) before[i]=processor.normalizedValue(i);
            const auto source=editorSelectedSourceValue(choices,selection);
            ASSERT_TRUE(source); ASSERT_EQ(*source,choices[selection].value);
            submitSource(processor,parameter,*source);
            EXPECT_NEAR(sourceValue(processor,parameter),*source,1e-4);
            for(int i=0;i<129;++i) if(i!=parameter) EXPECT_EQ(processor.normalizedValue(i),before[i]);
            EXPECT_EQ(editorChoiceDisplay(false,sourceValue(processor,parameter),choices),choices[selection].label);
        }
    }
}

TEST(EditorInteraction, CancelledOrInvalidPopupSelectionsHaveNoSourceValue)
{
    using namespace synth1x::host;
    for(int parameter=0;parameter<99;++parameter)
    {
        const auto choices=editorChoices(parameter);
        EXPECT_FALSE(editorSelectedSourceValue(choices,-1));
        EXPECT_FALSE(editorSelectedSourceValue(choices,static_cast<int>(choices.size())));
        EXPECT_FALSE(editorSelectedSourceValue(choices,999));
    }
}

TEST(EditorInteraction, EveryToggleHandlesHostCustomValuesAndCyclesOffOnOff)
{
    using namespace synth1x::host;
    ProcessorBridge processor;
    for(int parameter=0;parameter<99;++parameter) if(editorToggle(parameter))
    {
        SCOPED_TRACE(parameter);
        submitSource(processor,parameter,63);
        for(int expected:{0,1,0})
        {
            submitSource(processor,parameter,editorToggledSourceValue(sourceValue(processor,parameter)));
            EXPECT_NEAR(sourceValue(processor,parameter),expected,1e-5);
            EXPECT_EQ(editorChoiceDisplay(true,sourceValue(processor,parameter),{}),expected ? "ON" : "OFF");
        }
    }
}

TEST(EditorInteraction, HostAutomationAndStateRecallReachChoiceAndNumericPresentation)
{
    using namespace synth1x::host;
    ProcessorBridge processor,restored;
    submitSource(processor,64,4); // Chorus menu ordinal 2 is source word 4.
    submitSource(processor,9,-12);
    for (int destination : {41,46})
        submitSource(processor,destination,5);
    submitSource(processor,71,2); // Mod Env has its own destination list.
    const auto saved=processor.saveState();
    restored.restoreState(saved.data(),static_cast<int>(saved.size()));
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,64),editorChoices(64)),"4x");
    EXPECT_EQ(editorValueDisplay(9,sourceValue(restored,9)),"-12");
    for (int destination : {41,46})
        EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,destination),editorChoices(destination)),"Pulse Width");
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,71),editorChoices(71)),"Width");
    submitSource(restored,64,2);
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,64),editorChoices(64)),"2x");
    EXPECT_EQ(editorChoiceDisplay(false,127,editorChoices(64)),"Custom");
}

TEST(EditorInteraction, EffectKnobLabelsFollowTheSelectedType)
{
    using Labels = std::array<const char*,3>;
    const Labels drive {"Drive","Tone","Output"};
    const Labels phaser {"Depth","Rate","Feedback"};
    const std::array<Labels,10> expected {
        drive,drive,drive,Labels{"Hold","Bit Depth","Mix"},Labels{"Frequency",nullptr,"Mix"},
        Labels{"Comp","Attack","Output"},phaser,phaser,phaser,phaser
    };
    synth1x::host::ProcessorBridge processor;
    EXPECT_EQ(editorChoiceDisplay(false,0,editorChoices(78)),"Analog Distortion 1");
    EXPECT_EQ(editorChoiceDisplay(false,1,editorChoices(78)),"Analog Distortion 2");
    EXPECT_EQ(editorChoiceDisplay(false,2,editorChoices(78)),"Digital Distortion");
    EXPECT_EQ(editorChoiceDisplay(false,4,editorChoices(78)),"Ring Modulator");
    EXPECT_EQ(editorChoiceDisplay(false,6,editorChoices(78)),"Phaser (2 stage)");
    EXPECT_EQ(editorChoiceDisplay(false,7,editorChoices(78)),"Phaser (4 stage)");
    EXPECT_EQ(editorChoiceDisplay(false,8,editorChoices(78)),"Phaser (8 stage)");
    EXPECT_EQ(editorChoiceDisplay(false,9,editorChoices(78)),"Phaser (12 stage)");
    for (const auto& choice : editorChoices(78)) {
        submitSource(processor,78,choice.value);
        const auto labels=editorEffectKnobLabels(sourceValue(processor,78));
        for(std::size_t i=0;i<labels.size();++i)
            EXPECT_STREQ(labels[i],expected.at(choice.value)[i]) << choice.label << " knob " << i+1;
    }
    const auto custom=editorEffectKnobLabels(3.5);
    EXPECT_STREQ(custom[0],"Control 1");
    EXPECT_STREQ(custom[1],"Control 2");
    EXPECT_STREQ(custom[2],"Output");
}

TEST(EditorInteraction, EditingStepsDistinguishSelectorsCountsAndContinuousDials)
{
    using namespace synth1x::host;
    for(int parameter : {0,1,4,14,31,33,35,38,40,64,86,87,88,89,93,94,96,126})
    { SCOPED_TRACE(parameter); EXPECT_TRUE(parameterUsesIntegerSteps(parameter)); }
    for(int parameter : {5,8,15,19,20,25,29,43,52,61,62,63,75,50,51,90,128})
    { SCOPED_TRACE(parameter); EXPECT_FALSE(parameterUsesIntegerSteps(parameter)); }
    // Sparse source words and the full legacy range are not replaced by ordinals.
    EXPECT_EQ(editorSelectedSourceValue(editorChoices(64),2),4);
    ProcessorBridge processor;
    EXPECT_EQ(processor.parameter(64).maximum,127);
    EXPECT_EQ(processor.parameter(86).minimum,-1);
    EXPECT_EQ(processor.parameter(86).maximum,65535);
    // Editing policy must not become a loading/state quantizer.
    submitSource(processor,64,3.25);
    const auto before=processor.saveState();
    ProcessorBridge restored;
    restored.restoreState(before.data(),static_cast<int>(before.size()));
    EXPECT_NEAR(sourceValue(restored,64),3.25,1e-4);
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,64),editorChoices(64)),"Custom");
}

TEST(EditorInteraction, ContinuousUnitReadoutsKeepFractionalPositions)
{
    using namespace synth1x::host;
    // Midpoint positions give geometric means for the logarithmic scales.
    EXPECT_EQ(editorValueDisplay(25,63.5),"118.3 ms");
    EXPECT_EQ(editorValueDisplay(28,63.5),"774.6 ms");
    EXPECT_EQ(editorValueDisplay(61,63.5),"894 Hz");
    EXPECT_EQ(editorValueDisplay(62,64.5),"0.2 dB");
    EXPECT_EQ(editorValueDisplay(63,63.5),"3.16 Q");
    EXPECT_EQ(editorValueDisplay(19,64.25),"64.25");
}

TEST(EditorLibraryNavigation, EmptyClampedAndPagedMovementNeverWraps)
{
    using namespace synth1x::editor;using A=LibraryNavigation;
    EXPECT_FALSE(editorLibraryNavigation(0,16,{},0,A::next));
    EXPECT_EQ(editorLibraryNavigation(40,16,{},0,A::next),0u);
    EXPECT_EQ(editorLibraryNavigation(40,16,{},16,A::previous),16u);
    EXPECT_EQ(editorLibraryNavigation(40,16,0,0,A::previous),0u);
    EXPECT_EQ(editorLibraryNavigation(40,16,39,32,A::next),39u);
    EXPECT_EQ(editorLibraryNavigation(40,16,5,0,A::pageNext),21u);
    EXPECT_EQ(editorLibraryNavigation(40,16,5,0,A::pagePrevious),0u);
    EXPECT_EQ(editorLibraryNavigation(40,16,30,16,A::pageNext),39u);
    EXPECT_EQ(editorLibraryNavigation(40,16,30,16,A::first),0u);
    EXPECT_EQ(editorLibraryNavigation(40,16,0,0,A::last),39u);
    EXPECT_EQ(editorLibraryNavigation(3,16,12,99,A::next),2u);
}

TEST(EditorLibraryScroll, RevealsOnlyTheNeededRowsAndClampsToAFullLastViewport)
{
    EXPECT_EQ(editorLibraryScrollOffset(0,16,8),0);
    EXPECT_EQ(editorLibraryScrollOffset(3,16,8),0);
    EXPECT_EQ(editorLibraryScrollOffset(40,16,99),24);
    EXPECT_EQ(editorLibraryScrollOffset(40,16,-2),0);
    EXPECT_EQ(editorLibraryScrollOffset(40,16,2.25),2.25);
    EXPECT_EQ(editorLibraryReveal(40,16,0,15),0);
    EXPECT_EQ(editorLibraryReveal(40,16,0,16),1);
    EXPECT_EQ(editorLibraryReveal(40,16,8,7),7);
    EXPECT_EQ(editorLibraryReveal(40,16,0,39),24);
    EXPECT_EQ(editorLibraryReveal(40,16,8.5,8),8);
    EXPECT_EQ(editorLibraryReveal(40,16,8.5,24),9);
}

TEST(EditorLibraryScroll, TouchSlopKeepsTapsAndSwipesSeparate)
{
    EditorLibrarySwipe swipe(100,100);
    EXPECT_FALSE(swipe.move(102,96,0,40));
    EXPECT_TRUE(swipe.isTap(102,96));
    EXPECT_EQ(swipe.move(102,80,0,40),0.5);
    EXPECT_FALSE(swipe.isTap(100,100));
    EXPECT_EQ(swipe.move(100,100,0.5,40),0);
    EXPECT_FALSE(swipe.isTap(100,100));

    EditorLibrarySwipe horizontal(100,100);
    EXPECT_FALSE(horizontal.isTap(120,100));
    EXPECT_EQ(horizontal.move(120,100,3,40),3);
}

TEST(EditorLibraryScroll, SwipeCanReverseImmediatelyAtTheScrollBoundary)
{
    EditorLibrarySwipe swipe(100,100);
    EXPECT_EQ(editorLibraryScrollOffset(40,16,*swipe.move(100,60,24,40)),24);
    EXPECT_EQ(swipe.move(100,70,24,40),23.75);
}

TEST(EditorResize, ParentDimensionsScaleTheWholeCanvasForDpiAndKeyboard)
{
    EXPECT_FLOAT_EQ(*editorResizeScale(1600,1050,1,false),1.25f);
    EXPECT_FLOAT_EQ(*editorResizeScale(3200,2100,2,false),1.25f);
    EXPECT_FLOAT_EQ(*editorResizeScale(1600,1170,1,true),1.25f);
    EXPECT_FLOAT_EQ(*editorResizeScale(1600,840,1,false),1.f);
    EXPECT_FLOAT_EQ(*editorResizeScale(1280,1050,1,false),1.f);
    EXPECT_FLOAT_EQ(*editorResizeScale(1024,840,1,false),.8f);
    // Even a one-pixel height reduction must fit instead of retaining a scale
    // from the previous window size. Width and height are equally authoritative.
    EXPECT_FLOAT_EQ(*editorResizeScale(1600,1049,1,false),1049.f/840.f);
    EXPECT_FLOAT_EQ(*editorResizeScale(1500,984,1,false),984.f/840.f);
    EXPECT_FLOAT_EQ(*editorResizeScale(100,100,1,false),.5f);
    EXPECT_FLOAT_EQ(*editorResizeScale(320,240,1,false),.5f);
    EXPECT_FLOAT_EQ(*editorResizeScale(320,240,1,false,0.f,editorHostMinimumScale),.25f);
    EXPECT_FLOAT_EQ(*editorResizeScale(568,320,1,true,0.f,editorHostMinimumScale),320.f/936.f);
    EXPECT_FLOAT_EQ(*editorResizeScale(9000,9000,1,false),4.f);
    EXPECT_FALSE(editorResizeScale(0,840,1,false));
    EXPECT_FALSE(editorResizeScale(1280,0,1,false));
    EXPECT_FALSE(editorResizeScale(1280,840,0,false));
}

TEST(EditorResize, ParentOwnedBoundsKeepTheEffectsAndFooterVisible)
{
    // A wide tiled window must fit its height, rather than request a taller
    // parent that the window manager can refuse (issue #21).
    for (const bool keyboard : {false,true}) {
        const float logicalHeight=keyboard ? 936.f : 840.f;
        for (const float dpi : {1.f,1.5f,2.f}) {
            for (const auto bounds : {std::pair{1890,990},std::pair{900,1000},
                                      std::pair{1600,840},std::pair{1280,1050}}) {
                const int width=static_cast<int>(bounds.first*dpi);
                const int height=static_cast<int>(bounds.second*dpi);
                const float scale=*editorResizeScale(width,height,dpi,keyboard);
                EXPECT_LE(1280.f*scale*dpi,width+.001f);
                EXPECT_LE(logicalHeight*scale*dpi,height+.001f);
            }
        }
    }
}

TEST(EditorPresetFile, NamesStayInsideTheLibraryAndExportsUseOneFilename)
{
    EXPECT_EQ(libraryPresetPath("透明", "Live/Pads"), "Live/Pads/透明.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("Lead.SY1", ""), "Lead.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("Lead.Sy1X", ""), "Lead.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("Lead.Sy1X.Xml", ""), "Lead.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("Lead.xml", ""), "Lead.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("A.B", "User/"), "User/A.B.sy1x.xml");
    EXPECT_EQ(suggestedPresetName("Lead/Bass:1"), "Lead_Bass_1");
    EXPECT_EQ(suggestedPresetName(""), "Untitled");
    EXPECT_EQ(suggestedPresetName("  .sy1"), "Untitled");
    EXPECT_EQ(suggestedPresetName("透明.SY1"), "透明");
    EXPECT_EQ(suggestedPresetName("Pad.Sy1"), "Pad");
    EXPECT_EQ(suggestedPresetName("Pad.sY1X"), "Pad");
    EXPECT_EQ(suggestedPresetName("../Bank"), "_._Bank");
    for (auto name : {"", " ", ".sy1", ".sy1x", ".sy1x.xml", ".xml", "..", "../Pad", "X/Y", "X\\Y", "Lead\n2", "C:Drive"})
        EXPECT_TRUE(libraryPresetPath(name, "").empty()) << name;
    for (auto folder : {"..", "/outside", "Live//Pads", "X/../Y", ".hidden", "X\\Y", "C:/Sound"})
        EXPECT_TRUE(libraryPresetPath("Lead", folder).empty()) << folder;
    EXPECT_EQ(libraryPresetPath(std::string(246, 'a'), "").size(), 255u);
    EXPECT_TRUE(libraryPresetPath(std::string(247, 'a'), "").empty());
    EXPECT_EQ(suggestedPresetName(std::string(247, 'a')), "Untitled");
}

TEST(EditorPresetFile, PickerNamesKeepOneCompoundSuffix)
{
    for (auto name : {"Warm Pad", "Warm Pad.sy1", "Warm Pad.sy1x", "Warm Pad.xml", "Warm Pad.sy1.xml",
                      "Warm Pad.sy1x.xml", "Warm Pad.sy1x.xml.xml"})
        EXPECT_EQ(presetSaveFilename(name), "Warm Pad.sy1x.xml") << name;
    EXPECT_EQ(presetSaveFilename("Pad.v2.Sy1X.XML"), "Pad.v2.Sy1X.XML");
    EXPECT_EQ(suggestedPresetName("Pad.v2.Sy1X.XML"), "Pad.v2");
    EXPECT_EQ(presetSaveFilename("Pad.v2"), "Pad.v2.sy1x.xml");
    EXPECT_TRUE(presetSaveFilename(".sy1x.xml").empty());
    EXPECT_TRUE(presetSaveFilename(std::string(247, 'a')).empty());
}

TEST(EditorPresetFile, NewPresetsAndSubfoldersUsePortableNames)
{
    for (const auto* name : {"CON", "aux.Sy1X.Xml", "NuL", "pRn", "CONIN$", "conout$", "COM1",
                            "Lpt9.bank", "com\xc2\xb9", "LPT\xc2\xb2", "com\xc2\xb3", "aux .pad", ".Hidden", " Pad",
                            "Pad.", "Pad ", "Pad?.sy1x.xml", "Pad|Lead", "Sub/../Lead"})
    {
        SCOPED_TRACE(name);
        EXPECT_TRUE(presetSaveFilename(name).empty());
        EXPECT_TRUE(libraryPresetPath(name, "").empty());
        EXPECT_TRUE(libraryPresetPath("Lead", std::string("Live/") + name).empty());
        const auto suggestion = suggestedPresetName(name);
        EXPECT_FALSE(presetSaveFilename(suggestion).empty());
        EXPECT_FALSE(libraryPresetPath(suggestion, "").empty());
    }
    EXPECT_EQ(suggestedPresetName("CON.sy1"), "_CON");
    EXPECT_EQ(presetSaveFilename("Aux Pad"), "Aux Pad.sy1x.xml");
    EXPECT_EQ(libraryPresetPath("Com10", "LPT Bank"), "LPT Bank/Com10.sy1x.xml");
    EXPECT_EQ(presetSaveFilename("透明"), "透明.sy1x.xml");
}

TEST(SynthTabLayout, FullPanelRestoresEveryOriginalControlAfterUsingSectionTabs)
{
    const auto expectSame=[](EditorBounds a,EditorBounds b) {
        EXPECT_EQ(a.x,b.x);EXPECT_EQ(a.y,b.y);
        EXPECT_EQ(a.width,b.width);EXPECT_EQ(a.height,b.height);
    };
    for(float scale:{.5f,.75f,1.f,1.25f,4.f})
    {
        SCOPED_TRACE(scale);
        const auto area=desktopSynthTabArea(scale);
        const SynthTabLayout full(area,SynthTab::fx,false);
        ASSERT_EQ(full.panels.size(),editorPanels().size());
        for(std::size_t i=0;i<full.panels.size();++i)
        {
            const auto& source=editorPanels()[i];
            expectSame(full.panels[i],source.bounds);
            for(std::size_t cell=0;cell<source.controls.size();++cell)
                expectSame(full.control(i,cell),editorControlBounds(source,cell));
        }
        expectSame(full.delayTiming(),editorDelayTimingBounds);
        EXPECT_GE(area.tabs().height*scale,44.f-.5f);
        for(const auto page:{SynthTab::all,SynthTab::osc,SynthTab::filter,SynthTab::voice,SynthTab::mod,SynthTab::fx})
        {
            const SynthTabLayout synth(area,page);
            for(const auto& panel:synth.panels)
                if(panel.width)
                {
                    EXPECT_GE(panel.y,area.tabs().y+area.tabs().height);
                    EXPECT_LE(panel.y+panel.height,790);
                    EXPECT_LE(panel.x+panel.width,1260);
                }
        }
    }
}

TEST(SynthTabLayout, PreviewsUseSpareRoomAndLeaveControlRowsIntact)
{
    for(const auto area:{desktopSynthTabArea(1.f),mobileEditorLayout(1032,1376,false).synthArea(),
                         mobileEditorLayout(1376,1032,true).synthArea()})
    {
        const SynthTabLayout full(area,SynthTab::filter,false);
        for(int i=0;i<int(editorPanels().size());++i) EXPECT_EQ(full.preview(i).height,0);
        for(auto tab:{SynthTab::all,SynthTab::osc,SynthTab::filter,SynthTab::voice,SynthTab::mod,SynthTab::fx})
        {
            SCOPED_TRACE(synthTabLabels[int(tab)]);
            const SynthTabLayout layout(area,tab);
            for(int i=0;i<int(editorPanels().size());++i)
            {
                const auto graph=layout.preview(i);
                const auto panel=layout.panels[i];
                const bool visible=tab!=SynthTab::all && panel.width;
                ASSERT_EQ(graph.height>0,visible) << editorPanels()[i].title;
                if(!visible) continue;
                EXPECT_GE(graph.x,panel.x);
                EXPECT_LE(graph.x+graph.width,panel.x+panel.width);
                EXPECT_GE(graph.y,panel.y+layout.heading(i));
                for(int j=0;j<int(editorPanels()[i].controls.size());++j)
                {
                    const auto cell=layout.control(i,j);
                    EXPECT_GE(cell.y,graph.y+graph.height);
                    EXPECT_GE(cell.height*area.scale,85);
                }
            }
        }
    }
    for(const auto area:{desktopSynthTabArea(.5f),mobileEditorLayout(402,874,false).synthArea(),
                         mobileEditorLayout(874,402,false).synthArea()})
        for(auto tab:{SynthTab::osc,SynthTab::filter,SynthTab::voice,SynthTab::mod,SynthTab::fx})
        {
            const SynthTabLayout layout(area,tab);
            for(int i=0;i<int(editorPanels().size());++i) EXPECT_EQ(layout.preview(i).height,0);
        }
}

TEST(SynthTabLayout, OscillatorPreviewFitsAboveTheControlsInBothOrientations)
{
    for(const auto area:{desktopSynthTabArea(1.f),mobileEditorLayout(1024,768,false).synthArea()})
    {
        const SynthTabLayout layout(area,SynthTab::osc);
        const auto plot=layout.preview(0);
        EXPECT_GE(plot.height*area.scale,96.f);
        EXPECT_LE(plot.height*area.scale,166.f);
        EXPECT_GE(layout.control(0,0).y,plot.y+plot.height);
    }

    for(const auto& [width,height]:{std::pair{768,1024},std::pair{834,1194},std::pair{600,1050},
                                   std::pair{402,874}})
    {
        SCOPED_TRACE(::testing::Message()<<width<<"x"<<height);
        const auto area=mobileEditorLayout(width,height,false).synthArea();
        const SynthTabLayout layout(area,SynthTab::osc);
        const auto plot=layout.preview(0);
        const bool phone=width==402;
        if(phone) EXPECT_EQ(plot.height,0);
        else
        {
            // Leave space for the Sub row without stretching the two panes
            // to the full available height on narrow portrait tablets.
            EXPECT_GE(plot.height*area.scale,200.f);
            EXPECT_LE(plot.height*5,plot.width*2);
        }

        // On tablets the envelope and shared settings each fit on one row.
        std::vector<int> rows;
        EditorBounds previous{};
        for(int i=0;i<int(editorPanels()[0].controls.size());++i)
        {
            const auto cell=layout.control(0,i);
            EXPECT_GE(cell.y,plot.y+plot.height);
            if(!phone) EXPECT_GE(cell.height*area.scale,87.f);
            if(i==0 || cell.y!=previous.y)
            {
                EXPECT_GE(cell.y,previous.y+previous.height);
                rows.push_back(0);
            }
            else EXPECT_GE(cell.x,previous.x+previous.width);
            ++rows.back();
            previous=cell;
        }
        if(phone) EXPECT_EQ(rows,(std::vector<int>{2,4,3,3,2,3,2,3}));
        else EXPECT_EQ(rows,(std::vector<int>{2,4,3,3,5,5}));
    }
}

TEST(SynthTabLayout, TabletFxViewFitsAllFourPlotsInBothOrientations)
{
    for(const auto area:{mobileEditorLayout(768,1024,true).synthArea(),
                         mobileEditorLayout(1024,768,false).synthArea()})
    {
        const SynthTabLayout layout(area,SynthTab::fx);
        EXPECT_EQ(layout.panels[8].y,layout.panels[9].y);
        for(int panel=8;panel<12;++panel)
        {
            const auto plot=layout.preview(panel);
            EXPECT_GE(plot.height*area.scale,64.f);
            const auto cell=layout.control(panel,0);
            EXPECT_GE(cell.y,plot.y+plot.height);
            EXPECT_GE(std::min(cell.width,cell.height)*area.scale,85.f);
        }
    }
}

TEST(SynthTabLayout, ShorterFxViewKeepsTheDelayAndEqualizerPlots)
{
    const auto area=desktopSynthTabArea(.90f);
    const SynthTabLayout layout(area,SynthTab::fx);
    for(int panel=8;panel<12;++panel)
    {
        const auto plot=layout.preview(panel);
        EXPECT_EQ(plot.height>0,panel>=10);
        EXPECT_GE(layout.control(panel,0).height*area.scale,85.f);
        EXPECT_GE(layout.control(panel,0).y,plot.y+plot.height);
    }
}

TEST(EnvelopePreview, CompressedStagesMeetAndUseTheCorrectSustainLaw)
{
    for(float raw:{0.f,63.5f,127.f})
    {
        const EnvelopePreview filter(false,raw,raw,raw,raw);
        const EnvelopePreview amp(true,raw,raw,raw,raw);
        EXPECT_FLOAT_EQ(filter.hold,raw/127);
        EXPECT_LT(amp.peak,amp.settled);
        EXPECT_LT(amp.settled,amp.keyOff);
        EXPECT_LT(amp.keyOff,amp.end);
        EXPECT_LE(amp.end,1);
        EXPECT_FLOAT_EQ(amp.level(amp.peak/2),.5f);
        EXPECT_FLOAT_EQ(amp.level(amp.peak),1);
        EXPECT_FLOAT_EQ(amp.level(amp.settled),amp.hold);
        EXPECT_FLOAT_EQ(amp.level(amp.keyOff),amp.hold);
        EXPECT_LE(amp.level((amp.end+amp.keyOff)/2),amp.hold);
        EXPECT_FLOAT_EQ(amp.level(amp.end),0);
    }
    EXPECT_FLOAT_EQ(EnvelopePreview(true,0,0,63.5f,0).hold,
                    (synth1x::ampSustainLevel(63)+synth1x::ampSustainLevel(64))/2);
}

TEST(MobileEditorLayout, SynthStartsWithAUsablePage)
{
    using Page=SynthTab;
    EXPECT_EQ(initialMobileSynthTab(402,874),Page::osc);
    EXPECT_EQ(initialMobileSynthTab(874,402),Page::osc);
    EXPECT_EQ(initialMobileSynthTab(700,350),Page::osc);
    EXPECT_EQ(initialMobileSynthTab(1032,1376),Page::all);
    EXPECT_EQ(initialMobileSynthTab(1376,1032),Page::all);
}

TEST(SynthTabLayout, AcceptsClicksTapsAndHorizontalSwipesAtDifferentZoomLevels)
{
    using Page=SynthTab;
    const EditorBounds tabs{20,124,600,80};
    constexpr std::array pages{Page::all,Page::osc,Page::filter,Page::voice,Page::mod,Page::fx};
    ASSERT_EQ(synthTabLabels.size(),pages.size());
    for(int i=0;i<int(pages.size());++i)
    {
        const float x=70.f+100.f*i;
        EXPECT_EQ(synthTabGesture(Page::all,tabs,.5f,x,164,x+4,166),pages[i]);
    }
    // Compare physical distances at two zoom levels, including starts below the strip.
    for(float scale:{.5f,1.f,2.f,4.f})
    {
        const auto swipe=[&](Page page,float dx,float dy) {
            return synthTabGesture(page,tabs,scale,410,255,410+dx/scale,255+dy/scale);
        };
        EXPECT_EQ(synthTabGesture(Page::mod,tabs,scale,70,164,70-50/scale,164),Page::fx);
        EXPECT_EQ(swipe(Page::filter,-50,6),Page::voice);
        EXPECT_EQ(swipe(Page::filter,50,-6),Page::osc);
        EXPECT_EQ(swipe(Page::all,70,0),Page::all);
        EXPECT_EQ(swipe(Page::fx,-70,0),Page::fx);
        EXPECT_EQ(swipe(Page::filter,-50,-50),Page::filter);
        EXPECT_EQ(swipe(Page::filter,0,-90),Page::filter);
        EXPECT_EQ(swipe(Page::filter,20,0),Page::filter);
        EXPECT_EQ(swipe(Page::filter,2,0),Page::filter);
    }
}

TEST(MobileEditorLayout, AllPagesFillTheHostWithSeparatePanelsAndVisibleHitTargets)
{
    const auto overlaps=[](EditorBounds a,EditorBounds b) {
        return a.x<b.x+b.width && b.x<a.x+a.width && a.y<b.y+b.height && b.y<a.y+a.height;
    };
    for(const bool keyboard : {false,true})
    for(const auto& [width,height] : {std::pair{402,874},std::pair{874,402},std::pair{1032,1376},
                                    std::pair{1376,1032},std::pair{320,240},std::pair{360,640},
                                    std::pair{700,350}})
    {
        SCOPED_TRACE(::testing::Message()<<width<<"x"<<height<<" keyboard="<<keyboard);
        const auto layout=mobileEditorLayout(width,height,keyboard);
        EXPECT_NEAR(layout.width*layout.scale,width,layout.scale);
        EXPECT_NEAR(layout.height*layout.scale,height,layout.scale);
        EXPECT_EQ(layout.height-layout.footer,keyboard ? 146 : 50);
        const auto fixedScale=*editorResizeScale(width,height,1,keyboard,0,editorHostMinimumScale);
        if(height>width) EXPECT_GT(layout.scale,fixedScale);
        else EXPECT_FLOAT_EQ(layout.scale,fixedScale);

        const auto status=layout.statusBounds();
        EXPECT_GT(status.width,0);
        EXPECT_LT(status.x+status.width,layout.oversamplingBounds().x);
        const auto header=mobileLibraryHeader(layout.width);
        EXPECT_LT(editorLogoBounds.x+editorLogoBounds.width,layout.presetBounds().x);
        EXPECT_LT(editorLogoBounds.y+editorLogoBounds.height,header.summary.y);
        int right=0;
        for (const auto& field : {header.summary,header.comparison,header.copyA,header.copyB,
                                  header.add,header.save,header.tabs})
        {
            EXPECT_GT(field.x,right);
            EXPECT_GE(field.width,52);
            right=field.x+field.width;
        }
        EXPECT_EQ(right,layout.width-20);
        const EditorBounds body{20,124,layout.width-40,layout.footer-124};
        const auto checkTargets=[&](const std::vector<EditorBounds>& targets) {
            for(std::size_t i=0;i<targets.size();++i)
            {
                const auto a=targets[i];
                EXPECT_GT(a.width,0);EXPECT_GT(a.height,0);
                EXPECT_GE(a.x,body.x);EXPECT_GE(a.y,body.y);
                EXPECT_LE(a.x+a.width,body.x+body.width);
                EXPECT_LE(a.y+a.height,layout.footer);
                for(std::size_t j=0;j<i;++j) EXPECT_FALSE(overlaps(a,targets[j]));
            }
        };
        const auto midi=mobileMidiLayout(body);
        ASSERT_EQ(midi.controls.size(),editorMidiPanels().front().controls.size());
        std::vector<EditorBounds> fields(midi.controls.begin(),midi.controls.end());
        fields.push_back(midi.programs);
        for(const auto line:midi.dividers)fields.push_back(line);
        checkTargets(fields);
        const auto library=mobileLibraryLayout(layout);
        checkTargets({library.search,library.bank,library.previous,library.next,library.tags,
                      library.favorites,library.refresh,library.clear,library.matches,library.activity,
                      library.filters,library.list,library.manualLabel,library.manualTags,library.autoTags});
        EXPECT_EQ(library.list.width,body.width);
        EXPECT_GE(library.list.height,body.height*2/3);
        ASSERT_GT(library.rows,0u);
        const auto step=float(library.list.height)/library.rows;
        const auto offset=editorLibraryScrollLimit(100,library.rows);
        EXPECT_EQ(editorLibraryRow(library.list.height-1,library.list.height,offset,100,step),99u);
        EXPECT_FALSE(editorLibraryRow(library.list.height,library.list.height,offset,100,step));

        using Page=SynthTab;
        constexpr std::array groups{Page::osc,Page::filter,Page::filter,Page::mod,Page::mod,
                                    Page::voice,Page::voice,Page::voice,Page::fx,Page::fx,Page::fx,Page::fx};
        ASSERT_EQ(groups.size(),editorPanels().size());
        const auto tabs=layout.synthArea().tabs();
        for(const auto page:{Page::all,Page::osc,Page::filter,Page::voice,Page::mod,Page::fx})
        {
            SCOPED_TRACE(synthTabLabels[int(page)]);
            const SynthTabLayout synth(layout.synthArea(),page);
            EXPECT_EQ(synth.delayTiming().width>0,page==Page::all || page==Page::fx);
            std::vector<EditorBounds> sections{tabs};
            for(int i=0;i<int(groups.size());++i)
            {
                const auto& source=editorPanels()[i];
                SCOPED_TRACE(source.title);
                const auto panel=synth.panels[i];
                EXPECT_EQ(panel.width>0,page==Page::all || page==groups[i]);
                if(!panel.width)continue;
                sections.push_back(panel);
                if(page==Page::all)
                {
                    EXPECT_EQ(panel.x,layout.panels[i].x);
                    EXPECT_EQ(panel.width,layout.panels[i].width);
                }
                std::vector<EditorBounds> targets;
                for(int cell=0;cell<int(source.controls.size());++cell)
                {
                    const auto hit=synth.control(i,cell);
                    if(page!=Page::all && std::min(width,height)>=360)
                        EXPECT_GE(std::min(hit.width,hit.height)*layout.scale,44.f);
                    targets.push_back(hit);
                }
                if(std::string_view(source.title)=="DELAY")targets.push_back(synth.delayTiming());
                if(const auto plot=synth.preview(i);plot.height) targets.push_back(plot);
                checkTargets(targets);
                for(const auto target:targets)
                {
                    EXPECT_GE(target.x,panel.x);EXPECT_GE(target.y,panel.y+synth.heading(i));
                    EXPECT_LE(target.x+target.width,panel.x+panel.width);
                    EXPECT_LE(target.y+target.height,panel.y+panel.height);
                }
            }
            checkTargets(sections);
        }

        ASSERT_EQ(layout.panels.size(),editorPanels().size());
        for(std::size_t i=0;i<layout.panels.size();++i)
        {
            const auto& source=editorPanels()[i];
            SCOPED_TRACE(source.title);
            const auto panel=layout.panels[i];
            EXPECT_GE(panel.x,20);EXPECT_GE(panel.y,124);
            EXPECT_LE(panel.x+panel.width,layout.width-20);
            EXPECT_LE(panel.y+panel.height,layout.footer);
            for(std::size_t j=0;j<i;++j) EXPECT_FALSE(overlaps(panel,layout.panels[j]));
            std::vector<EditorBounds> targets;
            for(std::size_t cell=0;cell<source.controls.size();++cell)
            {
                SCOPED_TRACE(source.controls[cell].label);
                const auto target=mapEditorBounds(editorControlBounds(source,cell),source.bounds,panel);
                EXPECT_GE(target.width,50);EXPECT_GE(target.height,44);
                EXPECT_GE(target.x,panel.x);EXPECT_GE(target.y,panel.y+38);
                EXPECT_LE(target.x+target.width,panel.x+panel.width);
                EXPECT_LE(target.y+target.height,panel.y+panel.height);
                for(const auto other : targets) EXPECT_FALSE(overlaps(target,other));
                targets.push_back(target);
            }
        }
    }
}

TEST(EditorDisplayScale, AcceptsPercentagesWithoutDependingOnLocale)
{
    EXPECT_FLOAT_EQ(*editorScaleFromText("50"),.5f);
    EXPECT_FLOAT_EQ(*editorScaleFromText("400%"),4.f);
    EXPECT_FLOAT_EQ(*editorScaleFromText(" 125.5 % "),1.255f);
    EXPECT_EQ(editorScaleText(1.f),"100%");
    EXPECT_EQ(editorScaleText(1.255f),"125.5%");
    EXPECT_EQ(editorScaleText(990.f/840.f),"117.9%");
    for(const auto* text:{"","%","49.9","400.1","0","-100","nan","inf",
                          "1e100","125,5","100%%","100%garbage","100 200"})
        EXPECT_FALSE(editorScaleFromText(text))<<text;
    for(const int percent:editorScaleChoices)
        EXPECT_FLOAT_EQ(*editorScaleFromText(std::to_string(percent)+"%"),percent/100.f);
}

TEST(EditorDisplayScale, ActualScaleCanDifferFromTheRequestedPercentage)
{
    // A host/WM may keep a 1280x840 parent after the user requests 150%.
    const auto requested=*editorScaleFromText("150%");
    const auto accepted=*editorResizeScale(1280,840,1,false);
    EXPECT_GT(requested,accepted);
    EXPECT_EQ(editorScaleText(accepted),"100%");
    EXPECT_EQ(editorScaleText(*editorResizeScale(2560,1680,2,false)),"100%");
    EXPECT_EQ(editorScaleText(*editorResizeScale(1280,936,1,true)),"100%");
}

TEST(EditorDisplayScale, RepeatedKeyboardRequestsRetainTheChosenScaleAfterPixelRounding)
{
    for(const float dpi:{1.f,1.5f,2.f}) {
        float scale=.84375f;
        for(int cycle=0;cycle<20;++cycle) {
            const bool keyboard=cycle%2;
            const float logicalHeight=keyboard ? 936.f : 840.f;
            const int width=static_cast<int>(static_cast<int>(1280.f*scale)*dpi);
            const int height=static_cast<int>(static_cast<int>(logicalHeight*scale)*dpi);
            scale=*editorResizeScale(width,height,dpi,keyboard,scale);
            EXPECT_FLOAT_EQ(scale,.84375f);
        }
    }
    // Actual parent changes still win, even when only one pixel was removed.
    EXPECT_LT(*editorResizeScale(1600,1049,1,false,1.25f),1.25f);
}

TEST(EditorInteraction, DelayNotesPreserveSourceWordsAndFractionalRecall)
{
    const auto choices=editorChoices(35);
    ASSERT_EQ(choices.size(),19u);
    EXPECT_EQ(editorSelectedSourceValue(choices,0),1);
    EXPECT_EQ(editorChoiceDisplay(false,3,choices),"1/32");
    EXPECT_EQ(editorChoiceDisplay(false,7,choices),"1/16 dotted");
    EXPECT_EQ(editorChoiceDisplay(false,12,choices),"1/4");
    EXPECT_EQ(editorChoiceDisplay(false,19,choices),"1/1");
    EXPECT_TRUE(parameterUsesIntegerSteps(35));
    ProcessorBridge processor;submitSource(processor,35,7.25);
    const auto saved=processor.saveState();
    ProcessorBridge restored;restored.restoreState(saved.data(),static_cast<int>(saved.size()));
    EXPECT_NEAR(sourceValue(restored,35),7.25,1e-4);
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,35),choices),"Custom");
    EXPECT_EQ(restored.parameter(35).minimum,0);
    EXPECT_EQ(restored.parameter(35).maximum,127);
}

TEST(EditorResize, HostResizePreservesExactScaleAndFitsOnOnePixelReduction)
{
    const auto acknowledged=editorResizeScale(1600,1050,1,false,1.25f);
    ASSERT_TRUE(acknowledged);
    EXPECT_FLOAT_EQ(*acknowledged,1.25f);

    const auto resized=editorResizeScale(1600,1049,1,false,1.25f);
    ASSERT_TRUE(resized);
    EXPECT_LT(*resized,1.25f);
}

TEST(EditorInteraction, MidiAssignmentsReachRenderingAndSurvivePatchAndProjectRecall)
{
    for(const int version : {100,113,200})
    {
        SCOPED_TRACE(version);
        ProcessorBridge processor;
        std::string error;
        if(version!=200)ASSERT_TRUE(processor.loadPatch("Routing\nver="+std::to_string(version)+"\n86,45057\n87,19\n88,53248\n89,44\n50,127\n51,20\n",error))<<error;
        else {const auto patch=processor.savePatch();ASSERT_TRUE(processor.loadPatch(patch,error))<<error;}
        submitSource(processor,86,45057);
        submitSource(processor,88,53248);
        submitSource(processor,50,96.25);
        ASSERT_TRUE(processor.setMidiDestination(0,19));
        ASSERT_TRUE(processor.setMidiDestination(1,44));
        processor.prepare(48000,64);
        std::array<float,64> left{},right{};
        ASSERT_TRUE(processor.process(left.data(),right.data(),64,120));
        EXPECT_EQ(processor.engineForInspection().getRenderHistory().controllerRoutes[0].destination,19);
        ASSERT_TRUE(processor.setMidiDestination(0,-1));
        ASSERT_TRUE(processor.process(left.data(),right.data(),64,120));
        const auto& routes=processor.engineForInspection().getRenderHistory().controllerRoutes;
        EXPECT_EQ(routes[0].destination,-1);
        EXPECT_EQ(routes[0].source,45057);
        EXPECT_EQ(routes[1].destination,44);
        EXPECT_EQ(routes[1].source,53248);
        EXPECT_NEAR(sourceValue(processor,50),96.25,1e-4);
        // Host automation keeps its historical range; None is preserved in sound state.
        EXPECT_EQ(processor.parameter(87).minimum,0);
        EXPECT_EQ(processor.parameter(87).maximum,127);
        const auto state=processor.saveState();
        ProcessorBridge project;
        ASSERT_TRUE(project.tryRestoreState(state.data(),static_cast<int>(state.size())));
        EXPECT_EQ(project.midiDestination(0),-1);
        EXPECT_EQ(project.midiDestination(1),44);
        const auto patch=processor.savePatch();
        EXPECT_EQ(synth1x::parseContinuousPatch(patch).values[87],-1);
        ProcessorBridge file;
        ASSERT_TRUE(file.loadPatch(patch,error))<<error;
        EXPECT_EQ(file.midiDestination(0),-1);
        EXPECT_EQ(file.midiDestination(1),44);
        file.prepare(48000,64);
        ASSERT_TRUE(file.process(left.data(),right.data(),64,120));
        EXPECT_EQ(file.engineForInspection().getRenderHistory().controllerRoutes[0].destination,-1);
        ASSERT_TRUE(file.setMidiDestination(0,19));
        ASSERT_TRUE(file.process(left.data(),right.data(),64,120));
        EXPECT_EQ(file.engineForInspection().getRenderHistory().controllerRoutes[0].destination,19);
        const auto before=file.saveState();
        EXPECT_FALSE(file.setMidiDestination(0,0));
        EXPECT_FALSE(file.setMidiDestination(0,-2));
        EXPECT_FALSE(file.setMidiDestination(2,19));
        EXPECT_EQ(file.saveState(),before);
    }
}

TEST(EditorInteraction, ImportedDisabledDestinationHasANameAndExportsWithoutBecomingZero)
{
    ProcessorBridge processor;
    std::string error;
    ASSERT_TRUE(processor.loadPatch("Disabled\nver=113\n86,45057\n87,-1\n88,57344\n89,-1\n",error))<<error;
    const auto before=processor.saveState();
    for(int route=0;route<2;++route)
    {
        EXPECT_EQ(processor.midiDestination(route),-1);
        EXPECT_EQ(editorChoiceDisplay(false,processor.midiDestination(route),editorChoices(87+route*2)),"None");
    }
    EXPECT_EQ(processor.saveState(),before); // Displaying the editor does not edit the patch.
    const auto exported=synth1x::parseContinuousPatch(processor.savePatch());
    EXPECT_EQ(exported.values[87],-1);
    EXPECT_EQ(exported.values[89],-1);
}

TEST(EditorInteraction, MidiSensitivityShowsSignedDepthAndKeepsItsNeutralBandAndFractionalEdits)
{
    for(const int index : {50,51})
    {
        EXPECT_EQ(editorValueDisplay(index,0),"-100%");
        EXPECT_EQ(editorValueDisplay(index,20),"-68%");
        EXPECT_EQ(editorValueDisplay(index,63),"0%");
        EXPECT_EQ(editorValueDisplay(index,63.5),"0%");
        EXPECT_EQ(editorValueDisplay(index,64),"0%");
        EXPECT_EQ(editorValueDisplay(index,74),"+16%");
        EXPECT_EQ(editorValueDisplay(index,127),"+100%");
        EXPECT_EQ(editorValueDisplay(index,64.5),"+1%");
    }
}

TEST(EditorInteraction, DoubleClickResetsOnlyTheSelectedMidiSensitivityToNeutral)
{
    ProcessorBridge processor;
    std::string error;
    ASSERT_TRUE(processor.loadPatch("Routes\nver=113\n50,127\n51,127\n86,45057\n87,19\n88,45058\n89,29\n",error))<<error;
    processor.prepare(48000,64);
    std::array<float,64> left{},right{};
    for (int slot : {0,1})
    {
        const int parameter=50+slot;
        const auto reset=editorKnobDoubleClickSource(parameter);
        ASSERT_TRUE(reset);
        EXPECT_EQ(*reset,64);
        EXPECT_EQ(processor.parameter(parameter).defaultNormalized,0);
        submitSource(processor,51-slot,127);
        for (int start : {0,127})
        {
            submitSource(processor,parameter,start);
            EXPECT_NE(editorValueDisplay(parameter,sourceValue(processor,parameter)),"0%");
            submitSource(processor,parameter,*reset);
            EXPECT_EQ(editorValueDisplay(parameter,sourceValue(processor,parameter)),"0%");
            ASSERT_TRUE(processor.process(left.data(),right.data(),64,120));
            const auto& routes=processor.engineForInspection().getRenderHistory().controllerRoutes;
            EXPECT_EQ(routes[slot].sensitivity,0);
            EXPECT_EQ(routes[1-slot].sensitivity,1);
            EXPECT_EQ(routes[0].source,45057); EXPECT_EQ(routes[0].destination,19);
            EXPECT_EQ(routes[1].source,45058); EXPECT_EQ(routes[1].destination,29);
        }
    }
    EXPECT_FALSE(editorKnobDoubleClickSource(49));
    EXPECT_FALSE(editorKnobDoubleClickSource(52));
}

TEST(EditorInteraction, BendRangeMenuKeepsHostRangeAndRecalledOutOfMenuValues)
{
    const auto choices=editorChoices(40);
    ASSERT_EQ(choices.size(),25u);
    EXPECT_EQ(choices.front().value,0);
    EXPECT_EQ(choices.back().value,24);
    ProcessorBridge processor;
    EXPECT_EQ(processor.parameter(40).minimum,0);
    EXPECT_EQ(processor.parameter(40).maximum,127);
    submitSource(processor,40,30);
    const auto state=processor.saveState();
    ProcessorBridge restored;
    ASSERT_TRUE(restored.tryRestoreState(state.data(),static_cast<int>(state.size())));
    EXPECT_NEAR(sourceValue(restored,40),30,1e-4);
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,40),choices),"Custom");
    EXPECT_EQ(restored.saveState(),state);
    submitSource(restored,40,12);
    EXPECT_EQ(editorChoiceDisplay(false,sourceValue(restored,40),choices),"12 st");
}

TEST(EditorLibraryInteraction, VisibleTextTargetsSeparateFilteringFromSoundLoading)
{
    using A=LibraryRowAction;
    for(int width : {680,741,960,1240,1609,3800})
    {
        SCOPED_TRACE(width);
        const auto c=editorLibraryColumns(width);
        const auto tags=editorLibraryTags({"Warm","Velvet"},{"Mono"},width,[](std::string_view text) {
            return static_cast<float>(text.size()*6);
        });
        ASSERT_EQ(tags.size(),3u);
        EXPECT_EQ(tags.front().left,c.tagsLeft);
        EXPECT_FALSE(tags[0].automatic);EXPECT_TRUE(tags[2].automatic);
        const auto target=[&](float x) {return editorLibraryTarget(x,width,tags);};
        EXPECT_EQ(target(16).action,A::favorite);
        EXPECT_EQ(target(c.nameLeft+5).action,A::load);
        EXPECT_EQ(target(c.nameRight-1).action,A::load);
        EXPECT_EQ(target(c.nameRight+1).action,A::none);
        EXPECT_EQ(target(c.bankLeft+1).action,A::bank);
        EXPECT_EQ(target(c.bankRight-1).action,A::bank);
        EXPECT_EQ(target(c.bankRight+1).action,A::none);
        for(const auto& tag:tags)
        {
            const auto hit=target(tag.left+tag.width/2);
            EXPECT_EQ(hit.action,A::tag);EXPECT_EQ(hit.tag,tag.text);
            EXPECT_EQ(target(tag.left+tag.width+1).action,A::none);
        }
        EXPECT_EQ(target(width-40).action,A::none);
        EXPECT_EQ(target(width-10).action,A::none);
        EXPECT_EQ(target(-1).action,A::none);
    }
}

TEST(EditorLibraryInteraction, OverflowAndUtf8TagLabelsDoNotCreateHiddenClickTargets)
{
    using A=LibraryRowAction;
    const auto tags=editorLibraryTags({"柔らかい","Long label"},{"Hidden"},800,[](std::string_view text) {
        return text=="柔らかい" ? 40.f : text=="..." ? 18.f : 240.f;
    });
    ASSERT_EQ(tags.size(),2u);
    EXPECT_EQ(tags[0].text,"柔らかい");EXPECT_FALSE(tags[0].overflow);
    EXPECT_TRUE(tags[1].overflow);
    EXPECT_EQ(editorLibraryTarget(tags[0].left+1,800,tags).tag,"柔らかい");
    EXPECT_EQ(editorLibraryTarget(tags[1].left+1,800,tags).action,A::none);
    EXPECT_TRUE(editorLibraryTags({"Hidden"},{},400,[](std::string_view){return 40.f;}).empty());
}

TEST(EditorLibraryInteraction, FractionalScrollUsesTheRenderedRowAndRejectsClippedSpace)
{
    EXPECT_EQ(editorLibraryRow(0,510,.5,30,30),0u);
    EXPECT_EQ(editorLibraryRow(14,510,.5,30,30),0u);
    EXPECT_EQ(editorLibraryRow(15,510,.5,30,30),1u);
    EXPECT_EQ(editorLibraryRow(509,510,.5,30,30),17u);
    EXPECT_FALSE(editorLibraryRow(-1,510,.5,30,30));
    EXPECT_FALSE(editorLibraryRow(510,510,.5,30,30));
    EXPECT_FALSE(editorLibraryRow(0,510,0,0,30));
    EXPECT_FALSE(editorLibraryRow(60,510,0,2,30));
    EXPECT_EQ(editorLibraryRow(0,510,1.75,2,30),1u);
    EXPECT_FALSE(editorLibraryRow(8,510,1.75,2,30));
}

TEST(EditorLibraryInteraction, TagMenuAndInlineLinksShareCaseInsensitiveTogglingAndLimits)
{
    std::vector<std::string> tags{"Pad","柔らかい"};
    EXPECT_TRUE(editorToggleLibraryTag(tags,"pAD"));
    EXPECT_EQ(tags,(std::vector<std::string>{"柔らかい"}));
    EXPECT_TRUE(editorToggleLibraryTag(tags,"Mono"));
    EXPECT_EQ(tags,(std::vector<std::string>{"柔らかい","Mono"}));
    EXPECT_FALSE(editorToggleLibraryTag(tags,""));
    tags.clear();for(int i=0;i<32;++i)tags.push_back("Tag "+std::to_string(i));
    const auto full=tags;
    EXPECT_FALSE(editorToggleLibraryTag(tags,"More"));EXPECT_EQ(tags,full);
    EXPECT_TRUE(editorToggleLibraryTag(tags,"TAG 31"));
    EXPECT_TRUE(editorToggleLibraryTag(tags,"More"));EXPECT_EQ(tags.size(),32u);
}

TEST(EditorLibraryFilters, OverflowRetainsEveryHiddenFilterAndGapsHaveNoAction)
{
    using K=LibraryFilterKind;
    std::vector<EditorLibraryFilter> filters{{K::bank,"exact/bank/id","Bank: A very long bank path"},
        {K::query,"pad","Search: pad"},{K::favorites,{},"Favorites"},{K::tag,"柔らかい","Tag: 柔らかい"}};
    const auto measure=[](const auto& text){return static_cast<float>(text.size()*8);};
    const auto chips=editorLibraryFilterChips(filters,440,measure);
    ASSERT_EQ(chips.size(),2u);
    EXPECT_EQ(chips.front().index,0u);EXPECT_EQ(chips.front().remaining,0u);
    EXPECT_EQ(chips.front().width,240.f);
    EXPECT_EQ(chips.back().index,1u);EXPECT_EQ(chips.back().remaining,3u);
    EXPECT_LE(chips.back().left+chips.back().width,440.f);
    EXPECT_EQ(editorLibraryFilterChipAt(1,chips),&chips[0]);
    EXPECT_FALSE(editorLibraryFilterChipAt(242,chips));
    EXPECT_EQ(editorLibraryFilterChipAt(chips.back().left+1,chips),&chips.back());
    EXPECT_FALSE(editorLibraryFilterChipAt(439,chips));
    EXPECT_FALSE(editorLibraryFilterChipAt(-1,chips));
    EXPECT_EQ(filters[chips.back().index].value,"pad");
    EXPECT_EQ(filters.back().value,"柔らかい");
}

TEST(EditorLibraryFilters, FullWidthShowsAllFiltersAndNarrowWidthsStillExposeOverflow)
{
    using K=LibraryFilterKind;
    std::vector<EditorLibraryFilter> filters;
    for(int i=0;i<32;++i)filters.push_back({K::tag,"Tag "+std::to_string(i),"Tag "+std::to_string(i)});
    const auto measure=[](const auto& text){return static_cast<float>(text.size()*7);};
    const auto all=editorLibraryFilterChips(filters,3000,measure);
    ASSERT_EQ(all.size(),32u);EXPECT_EQ(all.back().remaining,0u);EXPECT_EQ(all.back().index,31u);
    const auto narrow=editorLibraryFilterChips(filters,40,measure);
    ASSERT_EQ(narrow.size(),1u);EXPECT_EQ(narrow.front().index,0u);
    EXPECT_EQ(narrow.front().remaining,32u);EXPECT_EQ(narrow.front().width,40.f);
    EXPECT_TRUE(editorLibraryFilterChips(filters,0,measure).empty());
    EXPECT_TRUE(editorLibraryFilterChips({},400,measure).empty());
    const std::vector<EditorLibraryFilter> shortLabels{{K::tag,"a","a"},{K::tag,"b","b"}};
    const auto exact=editorLibraryFilterChips(shortLabels,80,measure);
    ASSERT_EQ(exact.size(),2u);EXPECT_EQ(exact.back().remaining,0u);
}
