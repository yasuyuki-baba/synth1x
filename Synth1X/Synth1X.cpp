#include "Synth1X.h"
#include "host/PresetSession.h"
#include "host/PresetFiles.h"
#include "IPlug_include_in_plug_src.h"
#include "ParameterSetup.h"
#if defined(SYNTH1X_AUV3_BUILD)
#include "apple/AUv3Midi.h"
#include "editor/EditorResize.h"
#elif IPLUG_EDITOR
#include "editor/EditorPaletteWindow.h"
#endif
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <limits>

using namespace iplug;

std::filesystem::path Synth1X::configuredLibraryRoot()
{
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
    return macLibrary.restore();
#else
    return synth1x::host::PatchCatalog::userDirectory();
#endif
}

Synth1X::Synth1X(const InstanceInfo& info)
    : iplug::Plugin(info, MakeConfig(synth1x::host::ProcessorBridge::parameterCount+1, 1))
{
    for (int index=0; index<synth1x::host::ProcessorBridge::parameterCount; ++index)
    {
        synth1x::host::initializeHostParameter(*GetParam(index),index,processor.parameter(index));
    }
    GetParam(qualityParameter)->InitEnum("Oversampling",0,{"1x","2x","4x","8x","16x"},IParam::kFlagCannotAutomate,"Quality");
    syncParametersFromProcessor();
#if defined(CLAP_API) || defined(SYNTH1X_AUV3_BUILD)
    // Both APIs read GetDefault() when publishing the initial parameter values.
    for (int index = 0; index < synth1x::host::ProcessorBridge::parameterCount; ++index)
    {
        auto* parameter = GetParam(index);
        parameter->SetDefault(parameter->Value());
    }
#endif
    browser.capture(processor);comparison.reset(processor,browser);
    sessionBrowser=browser;
#if defined(APP_API)
    const auto session=synth1x::host::PresetFiles::loadStandaloneState();
    if(!session.empty()){IByteChunk chunk;chunk.PutBytes(session.data(),session.size());UnserializeState(chunk,0);}
#endif
#if IPLUG_EDITOR
    mMakeGraphicsFunc = [this]() {
#ifndef OS_IOS
        if (!editorPreferencesLoaded)
        {
            editorPreferencesLoaded = true;
            try
            {
                using synth1x::host::PresetFiles;
                const auto directory = PresetFiles::settingsDirectory();
                synthSectionTabs = PresetFiles::loadSynthSectionTabs(directory);
#ifndef SYNTH1X_AUV3_BUILD
                const float preferred = PresetFiles::loadDefaultEditorScale(directory);
#if defined(VST3_API) || defined(CLAP_API)
                // Ask the host for the initial size after the editor attaches.
                if (preferred != 1.f)
                    pendingInitialEditorScale = preferred;
#else
                editorScale = preferred;
#endif
#endif
            }
            catch (const std::exception&)
            {
                // A host can run without access to a user settings directory.
            }
        }
#endif
        auto* graphics = MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS,
                                      editorScale);
        // iPlug2 registers touch input only on supported devices.
        graphics->EnableMultiTouch(true);
        return graphics;
    };
    mLayoutFunc = [this](igraphics::IGraphics* graphics) { layoutEditor(graphics); };
#endif
}

#if defined(SYNTH1X_AUV3_BUILD)
bool Synth1X::OnHostRequestingSupportedViewConfiguration(int width, int height)
{
    // Logic and GarageBand offer 0 x 0 for the plug-in's preferred size.
    // Fixed-size views should still fit the panel when the keyboard opens.
    constexpr float minimum = synth1x::editor::editorHostMinimumScale;
    return (width == 0 && height == 0) || (width >= PLUG_WIDTH * minimum && height >= 936 * minimum);
}
#endif

void Synth1X::syncParametersFromProcessor()
{
    for (int index=0; index<synth1x::host::ProcessorBridge::parameterCount; ++index)
        GetParam(index)->SetNormalized(processor.normalizedValue(index));
    int choice=0;while((1<<choice)<processor.oversamplingFactor())++choice;
    GetParam(qualityParameter)->Set(choice);
}

void Synth1X::OnReset()
{
    if (GetSampleRate() > 0 && GetBlockSize() > 0)
    {
        processor.prepare(GetSampleRate(), GetBlockSize());
        editorSampleRate.store(static_cast<int>(GetSampleRate()),std::memory_order_relaxed);
        SetTailSize(static_cast<int>(std::min<double>(std::numeric_limits<int>::max(),
            std::ceil(GetSampleRate()*synth1x::host::ProcessorBridge::tailLengthSeconds))));
        syncQualityLatency();
        prepared = true;
    }
}
void Synth1X::OnActivate(bool active)
{
    if (!active) { processor.release(); prepared = false; }
    else if (!prepared) OnReset();
}
void Synth1X::syncQualityLatency()
{
    const int next=processor.latencySamples();
    if(next!=GetLatency())SetLatency(next);
}
void Synth1X::OnParamChange(int index)
{
    if(index==qualityParameter)processor.setOversamplingFactor(1<<GetParam(index)->Int());
    else processor.setNormalizedValue(index, GetParam(index)->GetNormalized());
}
void Synth1X::OnParamChange(int index, EParamSource source, int)
{
    if(source==kHost && index>=0 && index<synth1x::host::ProcessorBridge::parameterCount)
    {
        const auto* parameter=GetParam(index);
        // Hosts can echo every published value after a patch load. Compare the
        // SDK presentation (including discrete stepping) at bridge precision:
        // an unchanged echo must not replace legacy-converted controls or round
        // a fractional recalled selector. Explicit UI/native setters still run.
        const float published=static_cast<float>(parameter->ConstrainNormalized(processor.normalizedValue(index)));
        if(static_cast<float>(parameter->GetNormalized())==published)return;
    }
    OnParamChange(index);
}
void Synth1X::OnParamReset(EParamSource source)
{
    // iPlug2 broadcasts resets at initialization/activation. Replaying every
    // unchanged source setter would change native LFO/load history. Restore
    // already synchronizes DSP and parameters transactionally below.
    for (int index=0; index<synth1x::host::ProcessorBridge::parameterCount; ++index) OnParamChangeUI(index, source);
}
void Synth1X::ProcessMidiMsg(const IMidiMsg& message)
{
    if (message.StatusMsg() == IMidiMsg::kProgramChange)
    {
        if (message.mData1 < synth1x::host::PatchCatalog::programCount)
            pendingMidiProgram.store(message.mData1, std::memory_order_relaxed);
        return;
    }
    int offset = message.mOffset;
#if defined(SYNTH1X_AUV3_BUILD)
    offset = synth1x::host::auv3MidiOffset(offset);
#endif
    processor.enqueueMidi(offset, message.mStatus, message.mData1, message.mData2);
}
void Synth1X::ProcessBlock(sample**, sample** outputs, int frames)
{
    processor.process(outputs ? outputs[0] : nullptr, outputs ? outputs[1] : nullptr, frames, GetTempo());
}

bool Synth1X::loadCatalogPatch(const synth1x::host::CatalogPatch& item)
{
    if (!item.error.empty()) {
        browserStatus = item.error;
        return false;
    }
    std::string error;
    std::unique_lock lock(sessionMutex);
    if (stateRestored.load()) return false;
    if (!processor.loadProgram(item.patch.text, item.program, error, item.patch.name)) {
        browserStatus = error;
        return false;
    }
    // Any new sound invalidates a pending save prompt, including a manual
    // selection of the same file after editing.
    browserGeneration.fetch_add(1);
    selectedPatchId = item.id;
    keyboardPatchId = item.id;
    currentPatch = item.patch.name;
    browserStatus.clear();
    browser.capture(processor);
    sessionBrowser=captureBrowser();
    lock.unlock();
    notifyHostOfPatch();
    return true;
}

void Synth1X::pollMidiProgram()
{
    const int requested = pendingMidiProgram.exchange(-1, std::memory_order_relaxed);
    if (requested >= 0)
        waitingMidiProgram = requested;
    if (waitingMidiProgram < 0)
        return;
    // A network refresh can take seconds. Keep serving known assignments
    // from the current snapshot while its replacement is being prepared.
    if (libraryJob.valid() && (requested < 0 || !activeDownload ||
        libraryOperation != synth1x::editor::LibraryOperation::scan))
        return;

    const int number = waitingMidiProgram;
    std::string error;
    const auto id = catalog.readProgramAssignment(number, error);
    const auto* patch = id.empty() ? nullptr : catalog.findPatch(id);
#if IPLUG_EDITOR
    if (!id.empty() && !patch && libraryJob.valid()) return;
    if (!id.empty() && !patch && !midiProgramScanRequested) {
        midiProgramScanRequested = true;
        reloadCatalog();
        return;
    }
#endif
    midiProgramScanRequested = false;
    waitingMidiProgram = -1;
    if (patch) {
        loadCatalogPatch(*patch);
    } else if (!error.empty()) {
        browserStatus = std::move(error);
    } else if (!id.empty()) {
        browserStatus = "The sound assigned to PC " + std::to_string(number) + " is missing.";
    } else {
        return;
    }
#if IPLUG_EDITOR
    refreshBrowser();
#endif
}

synth1x::host::PresetBrowserState Synth1X::captureBrowser() const
{
    auto state=browser;state.query=libraryFilter.query;state.bankId=libraryFilter.bankId;state.tag=libraryFilter.tag;state.selectedTags=libraryFilter.selectedTags;
    state.favoritesOnly=libraryFilter.favoritesOnly;state.restricted=libraryFilter.registeredOnly;
    state.importedIds=libraryFilter.registeredIds;state.selectedId=selectedPatchId;state.patchName=currentPatch;
    state.scroll=static_cast<int>(resultOffset);state.page=page;return state;
}
void Synth1X::publishBrowser()
{
    auto view=captureBrowser();
    std::lock_guard lock(sessionMutex);
    if(!stateRestored.load())sessionBrowser=std::move(view);
}

bool Synth1X::consumeRestoredBrowser()
{
    if(!stateRestored.load())return false;
    {
        std::lock_guard lock(sessionMutex);
        browser=sessionBrowser;
        displayedSlot=comparison.activeSlot();
        stateRestored.store(false);
    }
    keyboardPatchId.clear();
    libraryFilter.query=browser.query;libraryFilter.bankId=browser.bankId;libraryFilter.tag.clear();libraryFilter.selectedTags=browser.selectedTags;
    if(libraryFilter.selectedTags.empty() && !browser.tag.empty())libraryFilter.selectedTags.push_back(browser.tag);
    libraryFilter.favoritesOnly=browser.favoritesOnly;libraryFilter.registeredOnly=browser.restricted;
    libraryFilter.registeredIds=browser.importedIds;selectedPatchId=browser.selectedId;currentPatch=browser.patchName;
    resultOffset=browser.scroll;page=browser.page;
    return true;
}
Synth1X::~Synth1X()
{
#if IPLUG_EDITOR
    cancelDownload();
#endif
#if IPLUG_EDITOR && !defined(SYNTH1X_AUV3_BUILD)
    closePaletteEditor();
#endif
    if(importPrompt){{std::lock_guard lock(importPrompt->mutex);importPrompt->alive=false;}importPrompt->changed.notify_all();}
#if defined(APP_API)
    try {std::string error;synth1x::host::PresetFiles::saveStandaloneState(synth1x::host::savePresetSession(processor,sessionBrowser,&comparison),error);}catch(const std::exception&){}
#endif
}
bool Synth1X::SerializeState(IByteChunk& chunk) const
{
    std::unique_lock lock(sessionMutex);
    const auto bytes=synth1x::host::savePresetSession(processor,sessionBrowser,&comparison);
    lock.unlock();
    chunk.PutBytes(bytes.data(),bytes.size());
    return true;
}
int Synth1X::UnserializeState(const IByteChunk& chunk,int start)
{
    if(start<0 || start>chunk.Size())return -1;
    std::unique_lock lock(sessionMutex);
    const int n=synth1x::host::restorePresetSession(chunk.GetData()+start,chunk.Size()-start,processor,sessionBrowser,&comparison);
    if(n<0)return -1;
    browserGeneration.fetch_add(1);
    syncParametersFromProcessor();
    stateRestored.store(true);
    lock.unlock();
    syncQualityLatency();
    return start+n;
}

void Synth1X::notifyHostOfPatch()
{
    syncParametersFromProcessor();
    // The framework synchronizes format-specific host readback before sending
    // notifications, without replaying setters into the loaded processor.
    DirtyParametersFromUI();
    SendCurrentParamValuesFromDelegate();
}

bool Synth1X::selectComparison(int slot)
{
    return changeComparison(slot, ComparisonAction::select);
}

bool Synth1X::copyComparison(int source)
{
    return changeComparison(source, ComparisonAction::copy);
}

bool Synth1X::changeComparison(int slot, ComparisonAction action)
{
    const bool selecting = action == ComparisonAction::select;
    std::unique_lock lock(sessionMutex);
    if (stateRestored.load() || libraryJob.valid() || (selecting && slot == comparison.activeSlot()))
        return false;

    browser.selectedId = selectedPatchId;
    browser.patchName = currentPatch;
    const bool changed = selecting ? comparison.select(slot, processor, browser)
                                   : comparison.copyFrom(slot, processor, browser);
    if (!changed)
        return false;

    selectedPatchId = browser.selectedId;
    currentPatch = browser.patchName;
    keyboardPatchId.clear();
    browserStatus.clear();
    browserGeneration.fetch_add(1);
    displayedSlot=comparison.activeSlot();
    sessionBrowser=captureBrowser();
    lock.unlock();
    notifyHostOfPatch();
    return true;
}

#if IPLUG_EDITOR && !defined(SYNTH1X_AUV3_BUILD)
namespace synth1x::editor::native
{
iplug::igraphics::IGraphics* makePaletteGraphics(iplug::igraphics::IGEditorDelegate& delegate)
{
    return iplug::igraphics::MakeGraphics(delegate,EditorPaletteWindow::width,EditorPaletteWindow::height,PLUG_FPS,1.f);
}
}
#endif
