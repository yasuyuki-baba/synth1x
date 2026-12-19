#pragma once
#include "IPlug_include_in_plug_hdr.h"
#include "ProcessorBridge.h"
#include "PatchCatalog.h"
#include "host/PatchComparison.h"
#include "editor/ComputerKeyboard.h"
#include "editor/EditorLibraryFilters.h"
#include "editor/EditorLibraryStatus.h"
#include "editor/EditorPalette.h"
#include <atomic>
#include <array>
#include <memory>
#include <future>
#include <mutex>
#include <condition_variable>

namespace synth1x::editor::native {class EditorPaletteWindow;}
namespace iplug::igraphics {class IGraphics; class IControl; struct IRECT;}

class Synth1X final : public iplug::Plugin, public synth1x::editor::PaletteOwner
{
public:
    const synth1x::editor::EditorPalette& currentPalette() const override {return editorPalette;}
    ~Synth1X() override;
    explicit Synth1X(const iplug::InstanceInfo& info);
#if defined(WASM_DSP_API)
    bool OnMessage(int msgTag, int ctrlTag, int dataSize, const void* data) override;
#elif defined(WASM_UI_API)
    void SendMidiMsgFromUI(const iplug::IMidiMsg& msg) override;
    int openWebBank(const std::string& name, const std::string& bytes, std::string& error);
    void finishWebPatch(bool loaded);
    bool handleWebComputerKey(int code, bool up, bool modified);
    void releaseWebComputerKeys();
#endif
#if !defined(WASM_UI_API)
    void ProcessBlock(iplug::sample**, iplug::sample** outputs, int frames) override;
    void ProcessMidiMsg(const iplug::IMidiMsg& message) override;
    void OnReset() override;
    void OnActivate(bool active) override;
#endif
    void OnParamChange(int index) override;
    void OnParamChange(int index, iplug::EParamSource source, int sampleOffset = -1) override;
    void OnParamReset(iplug::EParamSource source) override;
    bool SerializeState(iplug::IByteChunk& chunk) const override;
    int UnserializeState(const iplug::IByteChunk& chunk, int start) override;
#if !defined(WASM_DSP_API)
    void OnIdle() override;
    void OnUIOpen() override;
    void OnParentWindowResize(int width,int height) override;
    void OnUIClose() override;
#endif
#if defined(CLAP_API) && defined(__linux__)
    bool guiGetResizeHints(clap_gui_resize_hints_t* hints) noexcept override;
#endif
#if defined(VST3_API)
    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API getMidiControllerAssignment(Steinberg::int32, Steinberg::int16,
        Steinberg::Vst::CtrlNumber, Steinberg::Vst::ParamID&) override;
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID, Steinberg::Vst::ParamValue) override;
    Steinberg::tresult PLUGIN_API getUnitInfo(Steinberg::int32, Steinberg::Vst::UnitInfo&) override;
    Steinberg::tresult PLUGIN_API getUnitByBus(Steinberg::Vst::MediaType, Steinberg::Vst::BusDirection,
        Steinberg::int32, Steinberg::int32, Steinberg::Vst::UnitID&) override;
    Steinberg::int32 PLUGIN_API getProgramListCount() override;
    Steinberg::tresult PLUGIN_API getProgramListInfo(Steinberg::int32, Steinberg::Vst::ProgramListInfo&) override;
    Steinberg::tresult PLUGIN_API getProgramName(Steinberg::Vst::ProgramListID, Steinberg::int32,
        Steinberg::Vst::String128) override;
#endif

private:
#if defined(WASM_UI_API)
    bool selectWebPatch(const synth1x::host::CatalogPatch& item);
    std::string webPatchId;
    std::vector<uint8_t> webPatchState;
#endif
    void loadPalettePreferences();
    void showPaletteEditor();
    void updatePaletteEditor();
    void closePaletteEditor();
    std::string palettePreferenceError;
    synth1x::editor::EditorPalette editorPalette;
    synth1x::editor::EditorPaletteEdit paletteEdit;
    std::shared_ptr<synth1x::editor::native::EditorPaletteWindow> paletteWindow;
    friend struct Synth1XVst3PatchTest;
    static constexpr int qualityParameter=synth1x::host::ProcessorBridge::parameterCount;
    void syncParametersFromProcessor();
    void syncQualityLatency();
    void refreshOversampling();
    void refreshDelayTiming();
    void refreshEffectLabels(iplug::igraphics::IGraphics& graphics);
    void showOversamplingMenu(iplug::igraphics::IControl* caller);
    void requestEditorScale(float scale);
    void reconcileEditorWindowSize();
    void refreshEditorScale();
    float editorScale=1.f;
    float pendingInitialEditorScale=0.f;
    bool editorScaleInitialized=false;
    bool reconcileEditorScale=false;
    int displayedOversampling=0;
#if IPLUG_EDITOR
    std::unique_ptr<iplug::igraphics::IPopupMenu> qualityMenu;
#endif
    void layoutEditor(iplug::igraphics::IGraphics* graphics);
    void showPage(int page);
    void setKeyboardVisible(bool visible);
    void sendComputerNote(int note,int velocity);
    void releaseComputerNotes();
    void releaseKeyboardNotes();
    void updateKeyboardInput();
    synth1x::editor::ComputerKeyboard computerKeyboard;
    bool keyboardVisible = false;
    bool resizingParentWindow = false;
    void refreshBrowser();
    void showPresetMenu(iplug::igraphics::IControl* caller);
    void promptForBank();
    void promptForFolder();
    void showImportMenu(iplug::igraphics::IControl* caller);
    void importBanks(std::vector<std::string> paths);
    void confirmDroppedBanks(std::vector<std::string> paths);
    void reloadCatalog(bool queueIfBusy = false);
    void showImportConflict();
    void pollLibraryJob();
    void stepBank(int direction);
    void selectBank(const std::string& id);
    void toggleTagFilter(const std::string& tag);
    void removeLibraryFilter(const synth1x::editor::EditorLibraryFilter& filter);
    void showFilterMenu(iplug::igraphics::IControl* caller,
                        const std::vector<synth1x::editor::EditorLibraryFilter>& filters,
                        const iplug::igraphics::IRECT& bounds);
    void showBankMenu(iplug::igraphics::IControl* caller);
    void showScrollableLibraryMenu(iplug::igraphics::IControl* caller,
                                   const iplug::igraphics::IRECT& bounds);
    void showAutomaticTagMenu(iplug::igraphics::IControl* caller);
    void showTagMenu(iplug::igraphics::IControl* caller);
    bool handleLibraryKey(const iplug::IKeyPress& key,bool up);
    void changeFilter(const char* query);
    void loadLibraryPatch(std::size_t index);
    bool loadCatalogPatch(const synth1x::host::CatalogPatch&);
    void pollMidiProgram();
    void showProgramAssignment(iplug::igraphics::IControl*, const std::string& id, float x, float y);
    void showProgramAssignments(iplug::igraphics::IControl*);
    void stepPatch(int direction);
    void notifyHostOfPatch();
    bool selectComparison(int slot);
    bool copyComparison(int source);
    enum class ComparisonAction { select, copy };
    bool changeComparison(int slot, ComparisonAction action);
    void savePreset(bool saveAs);
    void showSaveMenu(iplug::igraphics::IControl*);
    void writePreset(const std::filesystem::path&, bool confirm, const std::string& title = {});
    synth1x::host::PresetBrowserState captureBrowser() const;
    bool consumeRestoredBrowser();
    void publishBrowser();
    // Only non-realtime session I/O, patch changes and editor publication use this lock.
    // Host callbacks never access the live editor strings or lists.
    mutable std::mutex sessionMutex;
    synth1x::host::PresetBrowserState sessionBrowser;
    int displayedSlot = 0;
    synth1x::host::PresetBrowserState browser;
    bool lastModified = false;
    std::atomic<uint64_t> browserGeneration {0};
    struct ImportPrompt {
        std::mutex mutex;
        std::condition_variable changed;
        bool alive = true, pending = false, answered = false;
        std::filesystem::path path;
        synth1x::host::ConflictChoice choice;
    };
    struct LibraryJob {
        synth1x::host::PatchCatalog catalog;
        synth1x::host::PresetImportResult imported;
        std::string error;
        uint64_t generation = 0;
        std::string savedId, savedName;
        std::array<double,synth1x::host::ProcessorBridge::parameterCount> savedBaseline{};
    };
    void applyLibraryJob(LibraryJob result);
    std::future<LibraryJob> libraryJob;
    synth1x::editor::LibraryOperation libraryOperation=synth1x::editor::LibraryOperation::scan;
    std::shared_ptr<ImportPrompt> importPrompt;
    bool conflictShown = false;
#if IPLUG_EDITOR
    std::unique_ptr<iplug::igraphics::IPopupMenu> libraryMenu, conflictMenu, saveMenu;
#endif
    synth1x::host::ProcessorBridge processor;
    synth1x::host::PatchComparison comparison;
    bool prepared = false;
#if defined(__EMSCRIPTEN__)
    synth1x::host::PatchCatalog catalog;
#else
    synth1x::host::PatchCatalog catalog {synth1x::host::PatchCatalog::userDirectory()};
#endif
    synth1x::host::CatalogFilter libraryFilter;
    bool catalogLoaded = false;
    bool catalogReloadPending = false;
    std::atomic<int> pendingMidiProgram {-1};
    int waitingMidiProgram = -1;
    bool midiProgramScanRequested = false;
    std::string selectedPatchId,keyboardPatchId;
    double resultOffset = 0;
    int page = 0;
    std::string currentPatch = "Init";
    std::string browserStatus;
#if IPLUG_EDITOR
    std::unique_ptr<iplug::igraphics::IPopupMenu> presetMenu;
#endif
    std::shared_ptr<int> dialogLifetime;
    std::atomic<bool> stateRestored {false};
};
