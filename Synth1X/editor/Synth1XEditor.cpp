#include "editor/EditorLibraryColumns.h"
#include "editor/EditorLibraryScroll.h"
#include "editor/EditorResize.h"
#include "../Synth1X.h"
#include "../about/AboutPanel.h"
#include "EditorControls.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "editor/EditorPages.h"
#include "editor/EditorFonts.h"
#include "editor/EditorInteraction.h"
#include "ScreenKeyboardControl.h"
#include "SynthTabsControl.h"
#include "host/PresetFiles.h"
#include "EditorKeyboardFocus.h"
#include "EditorWindowBounds.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

using namespace iplug;
using namespace iplug::igraphics;
using namespace synth1x::editor::native;

#ifdef SYNTH1X_AUV3_BUILD
static constexpr float minimumScale=synth1x::editor::editorHostMinimumScale;
#else
static constexpr float minimumScale=synth1x::editor::editorMinimumScale;
#endif

#if defined(CLAP_API) && defined(__linux__)
bool Synth1X::guiGetResizeHints(clap_gui_resize_hints_t* hints) noexcept
{
    if(!HasUI() || !GetUI())return false;
    // X11 hosts can cache the aspect ratio as a window-manager constraint.
    // Keyboard visibility changes the canvas ratio. Accept arbitrary host bounds
    // and let OnParentWindowResize fit the canvas uniformly inside them.
    *hints={true,true,false,0,0};
    return true;
}
#endif

void Synth1X::OnParentWindowResize(int width,int height)
{
    auto* graphics=GetUI();
    if(!graphics || resizingParentWindow)return;
    reconcileEditorScale=false;
#ifdef OS_IOS
    if(width<=0 || height<=0)return;
    resizingParentWindow=true;
    resizeMobileEditor(*graphics,width,height);
#else
    const auto scale=synth1x::editor::editorResizeScale(width,height,
        graphics->GetPlatformWindowScale(),keyboardVisible,graphics->GetDrawScale(),minimumScale);
    if(!scale)return;
    resizingParentWindow=true;
    // The parent already changed size. Suppress the SDK's relative parent
    // adjustment, which would otherwise apply the size delta a second time.
    graphics->Resize(PLUG_WIDTH,keyboardVisible ? 936 : PLUG_HEIGHT,*scale,false);
#if defined(VST3_API) || defined(CLAP_API)
    alignEditorToParentTop(graphics->GetWindow());
#endif
#endif
    const auto windowWidth=static_cast<int>(graphics->WindowWidth()*graphics->GetPlatformWindowScale());
    const auto windowHeight=static_cast<int>(graphics->WindowHeight()*graphics->GetPlatformWindowScale());
    SetEditorSize(windowWidth,windowHeight);
    resizingParentWindow=false;
    refreshEditorScale();
}

void Synth1X::requestEditorScale(float scale)
{
    auto* graphics=GetUI();
    if(!graphics || !std::isfinite(scale))return;
    scale=std::clamp(scale,minimumScale,synth1x::editor::editorMaximumScale);
#if defined(APP_API)
    if(const auto bounds=editorWindowBounds(graphics->GetWindow(),true))
        if(const auto fit=synth1x::editor::editorResizeScale(bounds->maximumWidth,bounds->maximumHeight,
            graphics->GetPlatformWindowScale(),keyboardVisible))scale=std::min(scale,*fit);
#endif
    releaseComputerNotes();
    const auto api=GetAPI();
    // Re-read the bounds for formats that negotiate a parent resize.
    reconcileEditorScale=api==kAPIAPP || api==kAPIVST3 || api==kAPICLAP;
#if defined(APP_API)
    // Request an exact client size, including when the old parent contains
    // unused space. The SDK's relative parent delta would retain that space.
    graphics->Resize(PLUG_WIDTH,keyboardVisible ? 936 : PLUG_HEIGHT,scale,false);
    requestStandaloneWindowSize(graphics->GetWindow(),
        static_cast<int>(graphics->WindowWidth()*graphics->GetPlatformWindowScale()),
        static_cast<int>(graphics->WindowHeight()*graphics->GetPlatformWindowScale()));
#else
    graphics->Resize(PLUG_WIDTH,keyboardVisible ? 936 : PLUG_HEIGHT,scale);
#endif
    refreshEditorScale();
}

void Synth1X::reconcileEditorWindowSize()
{
    auto* graphics = GetUI();
    if (!graphics)
        return;

    if (!reconcileEditorScale)
        return;

#if defined(APP_API)
    constexpr bool standalone = true;
#else
    constexpr bool standalone = false;
#endif
    if (const auto bounds = editorWindowBounds(graphics->GetWindow(), standalone))
        OnParentWindowResize(bounds->width, bounds->height);
}

void Synth1X::refreshEditorScale()
{
    if(auto* graphics=GetUI()) {
        editorScale=graphics->GetDrawScale();
#ifndef OS_IOS
        if(auto* control=graphics->GetControlWithTag(synthTabsTag)) {
            auto* tabs=control->As<SynthTabsControl>();
            if(tabs->layoutScale()!=std::min(1.f,editorScale))
                tabs->resize(synth1x::editor::desktopSynthTabArea(editorScale));
        }
#endif
        if(auto* control=graphics->GetControlWithTag(displayScaleTag))
            control->As<DisplayScaleControl>()->setScale(editorScale);
    }
}

void Synth1X::layoutEditor(IGraphics* graphics)
{
    if (graphics->NControls()) return;
    consumeRestoredBrowser();
    loadPalettePreferences();
    const auto appearance=nativeAppearance(editorPalette);
    const auto regular=synth1x::editor::editorRegularFont();
    const auto bold=synth1x::editor::editorBoldFont();
    const auto mono=synth1x::editor::editorMonoFont();
    graphics->LoadFont("Synth1XUI",regular.data,regular.size);
    graphics->LoadFont("Synth1XUIBold",bold.data,bold.size);
    graphics->LoadFont("Synth1XMono",mono.data,mono.size);
    graphics->EnableMouseOver(true);
    graphics->EnableTooltips(true);
    graphics->AttachControl(new BackgroundControl(graphics->GetBounds()));
    graphics->AttachControl(new HeaderControl(),headerTag);
    graphics->SetScaleConstraints(minimumScale,synth1x::editor::editorMaximumScale);
#ifndef SYNTH1X_AUV3_BUILD
    graphics->AttachCornerResizer(EUIResizerMode::Scale, false);
#endif
#ifndef OS_IOS
    graphics->AttachTextEntryControl();
#endif
    const IText text {Typography::input,appearance.text,"Synth1XUI"};
    graphics->AttachPopupMenuControl(text);
    const auto style = DEFAULT_STYLE.WithColor(kBG,appearance.panel).WithColor(kFG,appearance.control)
        .WithColor(kPR,appearance.accent).WithColor(kFR,appearance.panel).WithColor(kHL,appearance.accent)
        .WithDrawShadows(false).WithLabelText(text.WithSize(Typography::button))
        .WithValueText(text.WithSize(Typography::value).WithVAlign(EVAlign::Bottom)).WithRoundness(0.1f);
    graphics->AttachControl(new PaletteTextControl(IRECT(20,16,214,65),PLUG_NAME,text.WithFont("Synth1XUIBold").WithSize(29.f).WithAlign(EAlign::Near)));
    graphics->AttachControl(new PaletteTextControl(IRECT(20,62,214,78),"VIRTUAL ANALOG SYNTHESIZER",text.WithSize(11.f).WithAlign(EAlign::Near)));
    const auto& volume=synth1x::editor::editorMasterVolumeControl;
    auto* volumeControl=new PanelKnobControl(rect(synth1x::editor::editorMasterVolumeBounds),volume.parameter,volume.label,style);
    volumeControl->SetTooltip("Master volume. Click the value to enter a gain from 0 to 1.");
    graphics->AttachControl(volumeControl,parameterTag+volume.parameter);
    const auto& pan=synth1x::editor::editorPanControl;
    auto* panControl=new PanelKnobControl(rect(synth1x::editor::editorPanBounds),pan.parameter,pan.label,style);
    panControl->SetTooltip("Stereo balance. C is center. Click the value to edit the original 0-127 source value (64 is center).");
    graphics->AttachControl(panControl,parameterTag+pan.parameter);
#ifndef SYNTH1X_AUV3_BUILD
    graphics->AttachControl(new DisplayScaleControl(rect(synth1x::editor::editorDisplayScaleBounds),
        [this](float scale){requestEditorScale(scale);},
        [this](float scale) {
            std::string error;
            try
            {
                using synth1x::host::PresetFiles;
                if (PresetFiles::saveDefaultEditorScale(PresetFiles::settingsDirectory(),scale,error))
                    return;
            }
            catch (const std::exception& exception)
            {
                error = exception.what();
            }
            if (auto* ui = GetUI())
                ui->ShowMessageBox(error.c_str(),"Could not save default zoom",kMB_OK);
        }),displayScaleTag);
#endif
#ifndef OS_IOS
    auto* view=new ChoiceFieldControl(rect(synth1x::editor::editorViewBounds),"",0,"View",
        [this](IControl* caller){showViewMenu(caller);});
    view->SetTooltip("Choose the full Synth panel or section tabs.");
    graphics->AttachControl(view);
#endif
    graphics->AttachControl(new PaletteTextControl(rect(synth1x::editor::editorLibrarySummaryBounds),"",text.WithSize(Typography::label).WithAlign(EAlign::Near)),bankTag);
    graphics->AttachControl(new LibraryInputControl(IRECT(756,82,820,112),[this](IControl* caller) {
        if (activeDownload) cancelDownload();
        else showImportMenu(caller);
    },"Add...",style),addTag);
    graphics->AttachControl(new LibraryInputControl(IRECT(826,82,878,112),[this](IControl* caller){showSaveMenu(caller);},"Save",style),saveTag);
    graphics->AttachControl(new PresetDisplayControl(rect(synth1x::editor::editorPresetDisplayBounds),[this](IControl* caller) {
        showPresetMenu(caller);
    },"",style.WithColor(kBG,appearance.display).WithColor(kFG,appearance.display)
        .WithLabelText(text.WithFont("Synth1XMono").WithSize(Typography::patchTitle).WithFGColor(appearance.displayText))),presetTag);
    const auto comparisonStyle=style.WithColor(kPR,appearance.selectedRow)
        .WithValueText(text.WithSize(Typography::label).WithVAlign(EVAlign::Middle))
        .WithLabelText(text.WithSize(Typography::label).WithFGColor(appearance.muted));
    graphics->AttachControl(new IVTabSwitchControl(rect(synth1x::editor::editorComparisonBounds),[this](IControl* control) {
        selectComparison(control->As<IVTabSwitchControl>()->GetSelectedIdx());refreshBrowser();
    },std::vector<const char*>{"A","B"},"",comparisonStyle),comparisonTag);
    graphics->AttachControl(new ActionButtonControl(rect(synth1x::editor::editorCopyAToBBounds),[this](IControl*) {
        if(copyComparison(0))refreshBrowser();
    },"A>B",comparisonStyle),copyATag);
    graphics->AttachControl(new ActionButtonControl(rect(synth1x::editor::editorCopyBToABounds),[this](IControl*) {
        if(copyComparison(1))refreshBrowser();
    },"B>A",comparisonStyle),copyBTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(890,16,934,78),[this](IControl*) { stepPatch(-1); },"<",style),previousPatchTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(944,16,988,78),[this](IControl*) { stepPatch(1); },">",style),nextPatchTag);

    std::vector<const char*> labels(synth1x::editor::editorViews.begin(),synth1x::editor::editorViews.end());
    auto* tabs = new IVTabSwitchControl(IRECT(900,82,1260,112),[this](IControl* control) {
        showPage(control->As<IVTabSwitchControl>()->GetSelectedIdx());
    },labels,"",style.WithShowValue(false));
    tabs->SetValue(static_cast<double>(page)/(labels.size()-1));
    graphics->AttachControl(tabs,tabsTag);
    graphics->AttachControl(new SynthTabsControl(synthSectionTabs),synthTabsTag);

    for (std::size_t i=0;i<synth1x::editor::editorPanels().size();++i)
    {
        const auto& section=synth1x::editor::editorPanels()[i];
        graphics->AttachControl(new SectionControl(section),panelTag+static_cast<int>(i));
        for (std::size_t cell=0;cell<section.controls.size();++cell)
        {
            const auto& item=section.controls[cell];
            const auto bounds=rect(synth1x::editor::editorControlBounds(section,cell));
            const auto tint=nativeAppearance(editorPalette,synth1x::editor::paletteGroup(section.title)).heading;
            IControl* control=nullptr;
            if (synth1x::editor::editorToggle(item.parameter) || !synth1x::editor::editorChoices(item.parameter).empty())
                control=new SourceChoiceControl(bounds,item.parameter,item.label,[this,index=item.parameter] {
                    const auto& range=processor.parameter(index);
                    return range.minimum+processor.normalizedValue(index)*(range.maximum-range.minimum);
                });
            else control=new PanelKnobControl(bounds,item.parameter,item.label,style.WithColor(kPR,tint));
            const auto* help=synth1x::editor::editorControlHelp(item.parameter);
            const auto tooltip=help ? std::string(help) : processor.parameter(item.parameter).name;
            control->SetTooltip(tooltip.c_str());
            graphics->AttachControl(control,parameterTag+item.parameter);
        }
    }
    attachSectionPreviews(*graphics,editorSampleRate);
    // Group tempo and actual stereo tap times directly below Delay Time.
    const auto timingBounds=synth1x::editor::editorDelayTimingBounds;
    for(int line=0;line<3;++line)
    {
        auto* timing=new PaletteTextControl(IRECT(timingBounds.x,timingBounds.y+line*17,
            timingBounds.x+timingBounds.width,timingBounds.y+(line+1)*17),"",
            text.WithFGColor(appearance.muted).WithSize(Typography::auxiliary).WithAlign(EAlign::Center),synth1x::editor::PaletteRole::muted,"DELAY");
        timing->SetTooltip("Playback tempo and current left/right delay times, including Spread. Invalid host tempo uses 120 BPM.");
        graphics->AttachControl(timing,delayTimingTag+line);
    }
    refreshDelayTiming();
    displayedModulation.reset();
    refreshKnobDisplays(*graphics);
    for(std::size_t panelIndex=0;panelIndex<synth1x::editor::editorMidiPanels().size();++panelIndex)
    {
        const auto& section=synth1x::editor::editorMidiPanels()[panelIndex];
        graphics->AttachControl(new SectionControl(section),midiPanelTag+static_cast<int>(panelIndex));
        for(std::size_t cell=0;cell<section.controls.size();++cell)
        {
            const auto& item=section.controls[cell];
            const auto bounds=rect(synth1x::editor::editorMidiControlBounds(section,cell));
            IControl* control=nullptr;
            if(synth1x::editor::editorChoices(item.parameter).empty())
                control=new PanelKnobControl(bounds,item.parameter,item.label,style);
            else if(item.parameter!=87 && item.parameter!=89)
                control=new SourceChoiceControl(bounds,item.parameter,item.label,[this,index=item.parameter] {
                    const auto& range=processor.parameter(index);
                    return range.minimum+processor.normalizedValue(index)*(range.maximum-range.minimum);
                });
            else
                control=new SourceChoiceControl(bounds,item.parameter,item.label,[this,route=(item.parameter-87)/2] {
                    return processor.midiDestination(route);
                },[this,route=(item.parameter-87)/2](int destination) {
                    if(processor.setMidiDestination(route,destination))notifyHostOfPatch();
                });
            if(item.parameter==40)
                control->SetTooltip("Choose the ordinary pitch-bend range in semitones (0 to 24), independent of routing Pitch Bend to a destination.");
            graphics->AttachControl(control,parameterTag+item.parameter);
        }
    }
    graphics->AttachControl(new ActionButtonControl(IRECT(1036,136,1260,174),[this](IControl* caller) {
        showProgramAssignments(caller);
    },"Program Change...",style),midiProgramsTag);
    graphics->AttachControl(new PaletteTextControl(IRECT(20,802,530,826),"",text.WithFGColor(appearance.muted).WithSize(Typography::auxiliary).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),statusTag);
    graphics->AttachControl(new ActionButtonControl(rect(synth1x::editor::editorAboutBounds),[this](IControl*) {
        showAbout();
    },"About...",style),aboutTag);
#ifndef SYNTH1X_AUV3_BUILD
    const auto paletteStyle=DEFAULT_STYLE.WithColor(kBG,IColor(255,35,34,38)).WithColor(kFG,IColor(255,24,25,28))
        .WithColor(kFR,IColor(255,82,73,74)).WithColor(kPR,IColor(255,237,139,136))
        .WithDrawShadows(false).WithLabelText(IText(12,IColor(255,240,235,226),"Synth1XUI"));
    graphics->AttachControl(new ActionButtonControl(rect(synth1x::editor::editorPaletteBounds),[this](IControl*) {
        showPaletteEditor();
    },"Palette...",paletteStyle),paletteTag);
#endif
    auto* quality=new ChoiceFieldControl(rect(synth1x::editor::editorOversamplingBounds),"Oversampling",90,
        (std::to_string(processor.oversamplingFactor())+"x").c_str(),
        [this](IControl* caller){showOversamplingMenu(caller);});
    quality->SetTooltip("Click to choose oversampling. Higher factors reduce aliasing and use more CPU. Saved with the project.");
    graphics->AttachControl(quality,oversamplingTag);
    auto* keyboard=new ScreenKeyboardControl(IRECT(20,844,1260,924),36,84,true,
        appearance.keyboardWhite,appearance.control,appearance.accent,appearance.border,appearance.text);
    keyboard->SetText(text);
    graphics->AttachControl(keyboard,keyboardTag)->Hide(!keyboardVisible);
    graphics->AttachControl(new IVToggleControl(rect(synth1x::editor::editorKeyboardToggleBounds),[this](IControl* control) {
        setKeyboardVisible(control->GetValue()>.5);
    },"",style,"Keyboard","Keyboard"),keyboardToggleTag);
    graphics->SetKeyHandlerFunc([this,graphics](const IKeyPress& key,bool up) {
        // The SDK can route keys here when the pointer is outside the panel.
        if(auto* panel=graphics->GetControlWithTag(aboutPanelTag);panel && !panel->IsHidden())
            return up || panel->OnKeyDown(0,0,key);
        if(graphics->GetControlInTextEntry() || !editorKeyboardHasFocus(graphics->GetWindow())) {
            releaseComputerNotes();return false;
        }
        if(handleLibraryKey(key,up))return true;
        if(!keyboardVisible){releaseComputerNotes();return false;}
        const bool handled=computerKeyboard.key(key.VK,up,key.C || key.A,[this](int note,int velocity) {
            sendComputerNote(note,velocity);
        });
        return handled;
    });
    // A supplementary browser keeps sound-design controls on the main surface.
    graphics->AttachControl(new SearchControl(IRECT(20,136,320,172),libraryFilter.query.c_str(),text.WithAlign(EAlign::Near),[this](const char* query) {
        changeFilter(query);
    },"Search sounds..."),librarySearchTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(604,136,636,172),[this](IControl*) { stepBank(-1); },"<",style),previousBankTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(640,136,672,172),[this](IControl*) { stepBank(1); },">",style),nextBankTag);
    graphics->AttachControl(new FilterButtonControl(IRECT(332,136,600,172),[this](IControl* caller) { showBankMenu(caller); },"All banks",style),bankFilterTag);
    graphics->AttachControl(new FilterButtonControl(IRECT(684,136,874,172),[this](IControl* caller) { showTagMenu(caller); },"All tags",style),tagFilterTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(886,136,1034,172),[this](IControl*) {
        libraryFilter.favoritesOnly=!libraryFilter.favoritesOnly;keyboardPatchId.clear();resultOffset=0;browserStatus.clear();refreshBrowser();
    },"Favorites: off",style),favoritesTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(1046,136,1138,172),[this](IControl*) { reloadCatalog(true); },"Refresh",style),refreshTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(1150,136,1260,172),[this](IControl*) {
        libraryFilter={};keyboardPatchId.clear();resultOffset=0;browserStatus.clear();refreshBrowser();
    },"Clear filters",style),clearFiltersTag);
    graphics->AttachControl(new LibraryFiltersControl(IRECT(244,178,1260,202),
        [this](const synth1x::editor::EditorLibraryFilter& filter) { removeLibraryFilter(filter); },
        [this](IControl* caller,const std::vector<synth1x::editor::EditorLibraryFilter>& filters,const IRECT& bounds) {
            showFilterMenu(caller,filters,bounds);
        }),libraryFiltersTag);
    graphics->AttachControl(new PaletteTextControl(IRECT(20,180,226,200),"",text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),libraryMatchesTag);
    // The SDK owns the animation loop; the future owns whether work is active.
    graphics->AttachControl(new ILambdaControl(IRECT(20,200,226,202),[this](IControl* control,IGraphics& g,IRECT& bounds) {
        const auto appearance=nativeAppearance(editorPalette);
        g.FillRect(appearance.background,bounds);
        if(!libraryJob.valid())return;
        g.FillRect(appearance.border,bounds);
        const auto progress=std::clamp(control->GetAnimationProgress(),0.,1.);
        const auto phase=progress<.5 ? progress*2 : 2.-progress*2;
        const auto left=bounds.L+static_cast<float>(phase)*(bounds.W()-44.f);
        g.FillRect(appearance.accent,IRECT(left,bounds.T,left+44.f,bounds.B));
    },1100,true,false,kNoParameter,true),libraryActivityTag);
    constexpr auto columns=synth1x::editor::editorLibraryColumns(1240);
    graphics->AttachControl(new PaletteTextControl(IRECT(20+columns.nameLeft,204,20+columns.nameRight,226),"SOUND",text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),soundHeadingTag);
    graphics->AttachControl(new PaletteTextControl(IRECT(20+columns.bankLeft,204,20+columns.bankRight,226),"BANK",text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),bankHeadingTag);
    graphics->AttachControl(new PaletteTextControl(IRECT(20+columns.tagsLeft,204,1252,226),"TAGS",text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),tagsHeadingTag);
    graphics->AttachControl(new CatalogListControl(IRECT(20,228,1260,738),catalog,selectedPatchId,keyboardPatchId,
        [this](std::size_t index) { loadLibraryPatch(index); },
        [this](const std::string& id,bool favorite) {
            std::string error;if(!catalog.setFavorite(id,favorite,error))browserStatus=error;
            else browserStatus.clear();refreshBrowser();
        },
        [this](IControl* caller,const std::string& id,float x,float y) { showProgramAssignment(caller,id,x,y); },
        [this](const std::string& bank) { selectBank(bank); },
        [this](const std::string& tag) { toggleTagFilter(tag); },
        [this](double offset,std::size_t matches) {
            // Scrolling changes only the viewport. Keep the existing search and bank list.
            resultOffset=offset;
            {
                std::lock_guard lock(sessionMutex);
                if(!stateRestored.load())sessionBrowser.scroll=static_cast<int>(offset);
            }
            const auto status=synth1x::editor::editorLibraryStatus({libraryJob.valid(),catalogLoaded,
                libraryFilter.registeredOnly,libraryOperation,catalog.patches().size(),matches,libraryRows(),offset});
            if(auto* ui=GetUI())
                if(auto* label=ui->GetControlWithTag(libraryMatchesTag)) {
                    label->As<ITextControl>()->SetStr(status.matches.c_str());
                    label->SetDirty(false);
                }
        },[this](std::vector<std::string> paths) { importBanks(std::move(paths)); }),libraryListTag);
    graphics->AttachControl(new PaletteTextControl(IRECT(20,754,112,782),"Manual tags",text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted).WithAlign(EAlign::Near),synth1x::editor::PaletteRole::muted),selectedNameTag);
    graphics->AttachControl(new SearchControl(IRECT(116,754,1128,782),"",text.WithSize(Typography::button).WithAlign(EAlign::Near),[this](const char* tags) {
        std::string error;
        if(!selectedPatchId.empty() && !catalog.setTags(selectedPatchId,tags,error))browserStatus=error;
        else browserStatus="Tags saved. Separate tags with commas.";
        refreshBrowser();
    }),tagsEditTag);
    graphics->AttachControl(new ActionButtonControl(IRECT(1140,754,1260,782),[this](IControl* caller) {
        showAutomaticTagMenu(caller);
    },"Auto tags...",style.WithColor(kFG,appearance.background).WithColor(kFR,appearance.background)
        .WithLabelText(text.WithSize(Typography::auxiliary).WithFGColor(appearance.muted))),autoTagsTag);
    graphics->AttachControl(new babab::AboutPanel(graphics->GetBounds(),
        {PLUG_NAME,"synth1x","Synth1XUI",color(synth1x::editor::editorAppearance().accent)},
        [](IGraphics& g,const IRECT& bounds) {
            const IColor ink(255,242,245,249);
            g.DrawText(IText(32.f,ink,"Synth1XUIBold",EAlign::Near),PLUG_NAME,bounds);
        }),aboutPanelTag);
    refreshPalette(*graphics,editorPalette);
    refreshEditorScale();
    showPage(page);
    refreshBrowser();
}

void Synth1X::showPage(int next)
{
    const auto& pages=synth1x::editor::editorPages();
    if (next<0 || next>=static_cast<int>(synth1x::editor::editorViews.size())) return;
    page=next;
    {
        std::lock_guard lock(sessionMutex);
        if(!stateRestored.load())sessionBrowser.page=page;
    }
    if (auto* graphics=GetUI())
    {
        if(auto* tabs=graphics->GetControlWithTag(tabsTag)){tabs->SetValue(static_cast<double>(page)/(synth1x::editor::editorViews.size()-1));tabs->SetDirty(false);}
        for(int tag=libraryFirstTag;tag<=libraryLastTag;++tag)
            if(auto* control=graphics->GetControlWithTag(tag))control->Hide(page!=synth1x::editor::editorLibraryView);
        if(auto* tabs=graphics->GetControlWithTag(synthTabsTag))
            tabs->As<SynthTabsControl>()->showSynth(page==0);
        for(std::size_t panelIndex=0;panelIndex<synth1x::editor::editorMidiPanels().size();++panelIndex)
            if(auto* control=graphics->GetControlWithTag(midiPanelTag+static_cast<int>(panelIndex)))control->Hide(page!=1);
        if(auto* control=graphics->GetControlWithTag(midiProgramsTag))control->Hide(page!=1);
        for (std::size_t group=5;group<pages.size();++group)
            for (int index:pages[group].parameters)
                if (auto* control=graphics->GetControlWithTag(parameterTag+index)) control->Hide(page!=static_cast<int>(group)-4);
        // Invalidate the background as well as the newly visible controls so a
        // page transition clears the entire previous surface in one redraw.
        // Do not push parameter values or invoke control actions while repainting.
        graphics->SetAllControlsDirty();
    }
}

void Synth1X::refreshModulation(IGraphics& g)
{
    using namespace synth1x::editor;
    if(!g.NControls()) return; // A host may create graphics before opening the editor.
    // Keep each knob bound to just its own host parameter. Dependencies are
    // read-only, including during a drag, A/B recall and host automation.
    const auto dial=[&](int id) { return float(processor.normalizedValue(id))*127.f; };
    const auto choice=[&](int id) { return int(std::lround(dial(id))); };
    const auto route=[&](int enabled,int destination,int amount) {
        return ModulationInput::Route{choice(enabled)==1,choice(destination),dial(amount)};
    };
    const int second=choice(1);
    const ModulationInput input{
        .cutoff=dial(19),.filterDepth=dial(21),.pitch=dial(2),.fm=dial(45),.width=dial(8),
        .noise=second==4,.ring=choice(7)!=0,.pulse=choice(0)==2 || second==2,
        .oscillatorEnvelope=route(10,71,11),.lfos={route(57,41,44),route(58,46,49)}
    };
    if(displayedModulation==input) return;
    displayedModulation=input;
    const ModulationPreview preview(input);
    const auto update=[&](int id,ModulationRange range) {
        g.GetControlWithTag(parameterTag+id)->As<PanelKnobControl>()->setModulation(range);
    };
    update(19,preview.cutoff);
    update(2,preview.pitch);
    update(45,preview.fm);
    update(8,preview.width);
    g.GetControlWithTag(panelTag)->As<SectionControl>()->setModulationLegend(
        preview.pitch.hasEnvelope() || preview.fm.hasEnvelope() || preview.width.hasEnvelope(),
        preview.pitch.hasLfo() || preview.fm.hasLfo() || preview.width.hasLfo());
    g.GetControlWithTag(panelTag+1)->As<SectionControl>()->setModulationLegend(
        preview.cutoff.hasEnvelope(),preview.cutoff.hasLfo());
}

void Synth1X::refreshKnobDisplays(IGraphics& graphics)
{
    using namespace synth1x::editor;
    refreshModulation(graphics);
    // Repaint dependent values on a selector change, including A/B and host recall.
    const auto refreshRate=[&](int rate,int tempo) {
        if(auto* control=graphics.GetControlWithTag(parameterTag+rate))
            control->As<PanelKnobControl>()->setValueMode(processor.normalizedValue(tempo)!=0
                ? EditorValueMode::tempoSync : EditorValueMode::normal);
    };
    refreshRate(43,67);
    refreshRate(48,69);

    const auto& type=processor.parameter(78);
    const double source=type.minimum+processor.normalizedValue(78)*(type.maximum-type.minimum);
    const auto labels=editorEffectKnobLabels(source);
    const auto mode=editorEffectType(source)==3 ? EditorValueMode::decimator : EditorValueMode::normal;
    for (std::size_t index=0; index<labels.size(); ++index)
        if (auto* control=graphics.GetControlWithTag(parameterTag+79+static_cast<int>(index))) {
            auto* knob=control->As<PanelKnobControl>();
            knob->setValueMode(mode);
            const bool unused=labels[index]==nullptr;
            const auto* label=unused ? "Unused" : labels[index];
            if (std::string_view(knob->GetLabelStr())!=label) {
                knob->SetLabelStr(label);
                knob->SetTooltip(label);
                // Refit longer labels immediately in narrow tab layouts.
                if(!knob->IsHidden()) knob->OnResize();
            }
            if (knob->IsDisabled()!=unused)
                knob->SetDisabled(unused);
        }
}

void Synth1X::refreshDelayTiming()
{
    auto* graphics=GetUI();if(!graphics)return;
    const auto timing=processor.delayTiming();
    std::array<std::string,3> labels {"-- BPM","L -- ms","R -- ms"};
    if(timing.bpm>0)
    {
        char text[64];
        std::snprintf(text,sizeof(text),"%.2f BPM",static_cast<double>(timing.bpm));labels[0]=text;
        std::snprintf(text,sizeof(text),"L %.2f ms",static_cast<double>(timing.leftMilliseconds));labels[1]=text;
        std::snprintf(text,sizeof(text),"R %.2f ms",static_cast<double>(timing.rightMilliseconds));labels[2]=text;
    }
    for(int line=0;line<3;++line)
        if(auto* control=graphics->GetControlWithTag(delayTimingTag+line))
            control->As<ITextControl>()->SetStr(labels[line].c_str());
}

void Synth1X::refreshOversampling()
{
    syncQualityLatency();
    if(auto* graphics=GetUI())
        if(auto* control=graphics->GetControlWithTag(oversamplingTag))
        {
            control->As<ChoiceFieldControl>()->setText((std::to_string(processor.oversamplingFactor())+"x").c_str());
            control->SetDirty(false);
        }
    displayedOversampling=processor.oversamplingFactor();
}
#ifndef OS_IOS
void Synth1X::showViewMenu(IControl* caller)
{
    viewMenu=std::make_unique<IPopupMenu>();
    viewMenu->AddItem("Full Panel")->SetChecked(!synthSectionTabs);
    viewMenu->AddItem("Section Tabs")->SetChecked(synthSectionTabs);
    viewMenu->SetFunction([this](IPopupMenu* menu) {
        const int index=menu->GetChosenItemIdx();
        auto* ui=GetUI();
        if(index<0 || !ui) return;
        const bool tabbed=index==1;
        if(tabbed==synthSectionTabs) return;
        synthSectionTabs=tabbed;
        ui->GetControlWithTag(synthTabsTag)->As<SynthTabsControl>()->setTabbed(tabbed);

        std::string error;
        try
        {
            using synth1x::host::PresetFiles;
            if(PresetFiles::saveSynthSectionTabs(PresetFiles::settingsDirectory(),synthSectionTabs,error))
                return;
        }
        catch(const std::exception& exception)
        {
            error=exception.what();
        }
        ui->ShowMessageBox(error.c_str(),"Could not save the Synth view",kMB_OK);
    });
    caller->GetUI()->CreatePopupMenu(*caller,*viewMenu,caller->GetRECT());
}
#endif

void Synth1X::showOversamplingMenu(IControl* caller)
{
    qualityMenu=std::make_unique<IPopupMenu>("Oversampling");
    for(int factor:{1,2,4,8,16})
        qualityMenu->AddItem((std::to_string(factor)+"x").c_str())->SetChecked(factor==processor.oversamplingFactor());
    qualityMenu->SetFunction([this](IPopupMenu* menu) {
        const int index=menu->GetChosenItemIdx();if(index<0 || index>4)return;
        BeginInformHostOfParamChange(qualityParameter);
        SendParameterValueFromUI(qualityParameter,GetParam(qualityParameter)->ToNormalized(index));
        EndInformHostOfParamChange(qualityParameter);
        refreshOversampling();
    });
    caller->GetUI()->CreatePopupMenu(*caller,*qualityMenu,caller->GetRECT());
}
void Synth1X::OnIdle()
{
    if(consumeRestoredBrowser())
    {
        showPage(page);
        refreshBrowser();
    }
#ifndef SYNTH1X_AUV3_BUILD
    updatePaletteEditor();
    if (pendingInitialEditorScale > 0.f && GetUI())
    {
        const float scale = pendingInitialEditorScale;
        pendingInitialEditorScale = 0.f;
        requestEditorScale(scale);
    }
    else
#endif
    {
        reconcileEditorWindowSize();
    }
#if defined(VST3_API) || defined(CLAP_API)
    // Hosts can attach or reposition the native view after a resize callback.
    if(auto* graphics=GetUI())alignEditorToParentTop(graphics->GetWindow());
#endif
    refreshEditorScale();
    refreshDelayTiming();
    if(displayedOversampling!=processor.oversamplingFactor())refreshOversampling();
    updateKeyboardInput();
    showImportConflict();
    pollLibraryJob();
    pollMidiProgram();
    if (auto* graphics=GetUI())
    {
        if(auto* tabs=graphics->GetControlWithTag(synthTabsTag))
            tabs->As<SynthTabsControl>()->releaseUncapturedDrag();
        refreshKnobDisplays(*graphics);
        // Moving a dial only changes the edit marker. Keep the current
        // results, scroll position and any in-progress tag edits intact.
        const bool modified=browser.modified(processor);
        if(modified!=lastModified)
        {
            lastModified=modified;
            if(auto* control=graphics->GetControlWithTag(presetTag))
                control->As<PresetDisplayControl>()->setTitle(currentPatch,modified);
        }
    }
}
bool Synth1X::showAbout()
{
    auto* graphics=GetUI();
    auto* panel=graphics?graphics->GetControlWithTag(aboutPanelTag):nullptr;
    if(!panel)return false;
    releaseKeyboardNotes();
    panel->As<babab::AboutPanel>()->Open();
    return true;
}

void Synth1X::OnUIOpen()
{
    releaseKeyboardNotes();
    dialogLifetime=std::make_shared<int>(0);
    iplug::Plugin::OnUIOpen();
    setKeyboardVisible(keyboardVisible);
    // The host may attach the editor after OnUIOpen. Fit once when its bounds
    // become available; subsequent host resizes arrive through the delegate.
    reconcileEditorScale=true;
    if(!libraryJob.valid()) {
        auto root=configuredLibraryRoot();
        if(!root.empty() && root!=catalog.root()){catalog=synth1x::host::PatchCatalog(root);catalogLoaded=false;libraryFilter={};selectedPatchId.clear();resultOffset=0;}
    }
    reloadCatalog();
}
void Synth1X::OnUIClose()
{
    if(auto* graphics=GetUI())
        if(auto* tabs=graphics->GetControlWithTag(synthTabsTag))
            tabs->As<SynthTabsControl>()->cancelGesture();
    cancelDownload();
    unlinkMenuPending = false;
#ifndef SYNTH1X_AUV3_BUILD
    closePaletteEditor();
#endif
    refreshEditorScale();
    reconcileEditorScale=false;
    releaseKeyboardNotes();
    keyboardVisible=false;
    dialogLifetime.reset();
    if(importPrompt){{std::lock_guard lock(importPrompt->mutex);importPrompt->alive=false;}importPrompt->changed.notify_all();}
    conflictShown=false;
    iplug::Plugin::OnUIClose();
}


void Synth1X::setKeyboardVisible(bool visible)
{
    if(!visible)releaseKeyboardNotes();
    keyboardVisible=visible;
    if(auto* graphics=GetUI()) {
        if(auto* control=graphics->GetControlWithTag(keyboardTag))control->Hide(!visible);
        if(auto* toggle=graphics->GetControlWithTag(keyboardToggleTag)) {
            toggle->SetValue(visible ? 1. : 0.);toggle->SetDirty(false);
        }
#ifdef SYNTH1X_AUV3_BUILD
        // The host keeps its bounds when the on-screen keyboard changes height.
        reconcileEditorScale=true;
        reconcileEditorWindowSize();
#else
        requestEditorScale(graphics->GetDrawScale());
#endif
        graphics->SetAllControlsDirty();
    }
}
void Synth1X::sendComputerNote(int note,int velocity)
{
    IMidiMsg message;
    if(velocity>0)message.MakeNoteOnMsg(note,velocity,0);
    else message.MakeNoteOffMsg(note,0);
    SendMidiMsgFromUI(message);
    SendMidiMsgFromDelegate(message);
}
void Synth1X::releaseComputerNotes()
{
    computerKeyboard.release([this](int note,int velocity) {
        sendComputerNote(note,velocity);
    });
}
void Synth1X::releaseKeyboardNotes()
{
    releaseComputerNotes();
    if(auto* graphics=GetUI())
        if(auto* control=graphics->GetControlWithTag(keyboardTag))control->As<ScreenKeyboardControl>()->releaseKey();
}
void Synth1X::updateKeyboardInput()
{
    auto* graphics=GetUI();
    if(!graphics || !keyboardVisible)return;
    if(!editorKeyboardHasFocus(graphics->GetWindow()))releaseKeyboardNotes();
    else if(graphics->GetControlInTextEntry())releaseComputerNotes();
    if(auto* control=graphics->GetControlWithTag(keyboardTag))
        control->As<ScreenKeyboardControl>()->releaseUncapturedTouches();
}
