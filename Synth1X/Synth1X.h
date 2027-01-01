#pragma once
#include "IPlug_include_in_plug_hdr.h"
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
#include "apple/MacLibraryAccess.h"
#endif
#include "ProcessorBridge.h"
#include "PatchCatalog.h"
#include "host/PatchComparison.h"
#include "host/LibraryUrl.h"
#include "editor/ComputerKeyboard.h"
#include "editor/EditorLibraryFilters.h"
#include "editor/EditorLibraryStatus.h"
#include "editor/EditorPalette.h"
#include "editor/ModulationPreview.h"
#include <atomic>
#include <array>
#include <memory>
#include <future>
#include <functional>
#include <mutex>
#include <optional>
#include <condition_variable>

namespace synth1x::editor::native {class EditorPaletteWindow;}

class Synth1X final : public iplug::Plugin, public synth1x::editor::PaletteOwner
{
public:
    const synth1x::editor::EditorPalette& currentPalette() const override {return editorPalette;}
    ~Synth1X() override;
    explicit Synth1X(const iplug::InstanceInfo& info);
    void ProcessBlock(iplug::sample**, iplug::sample** outputs, int frames) override;
    void ProcessMidiMsg(const iplug::IMidiMsg& message) override;
    void OnReset() override;
    void OnActivate(bool active) override;
    void OnParamChange(int index) override;
    void OnParamChange(int index, iplug::EParamSource source, int sampleOffset = -1) override;
    void OnParamReset(iplug::EParamSource source) override;
    bool SerializeState(iplug::IByteChunk& chunk) const override;
    int UnserializeState(const iplug::IByteChunk& chunk, int start) override;
    void OnIdle() override;
    void OnUIOpen() override;
    void OnParentWindowResize(int width,int height) override;
    void OnUIClose() override;
#if defined(APP_API)
    bool OnHostRequestingAboutBox() override {return showAbout();}
#endif
#if defined(SYNTH1X_AUV3_BUILD)
    bool OnHostRequestingSupportedViewConfiguration(int width, int height) override;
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
    void refreshKnobDisplays(iplug::igraphics::IGraphics& graphics);
    void refreshModulation(iplug::igraphics::IGraphics& graphics);
    std::optional<synth1x::editor::ModulationInput> displayedModulation;
    void showOversamplingMenu(iplug::igraphics::IControl* caller);
    void requestEditorScale(float scale);
    void reconcileEditorWindowSize();
    void refreshEditorScale();
    float editorScale=1.f;
    float pendingInitialEditorScale=0.f;
    bool editorPreferencesLoaded=false;
    bool reconcileEditorScale=false;
    int displayedOversampling=0;
    std::atomic<int> editorSampleRate{48000};
    std::unique_ptr<iplug::igraphics::IPopupMenu> qualityMenu;
#ifndef OS_IOS
    bool synthSectionTabs=false;
    std::unique_ptr<iplug::igraphics::IPopupMenu> viewMenu;
    void showViewMenu(iplug::igraphics::IControl* caller);
#else
    static constexpr bool synthSectionTabs=true;
    void promptForMobileSave(const std::string& folder);
    void resizeMobileEditor(iplug::igraphics::IGraphics& graphics,int width,int height);
#endif
    void layoutEditor(iplug::igraphics::IGraphics* graphics);
    void showPage(int page);
    void setKeyboardVisible(bool visible);
    void sendComputerNote(int note,int velocity);
    void releaseComputerNotes();
    bool showAbout();
    void releaseKeyboardNotes();
    void updateKeyboardInput();
    synth1x::editor::ComputerKeyboard computerKeyboard;
    bool keyboardVisible = false;
    bool resizingParentWindow = false;
    std::size_t libraryRows();
    void refreshBrowser();
    void showPresetMenu(iplug::igraphics::IControl* caller);
    void promptForImport(bool folder);
    void showImportMenu(iplug::igraphics::IControl* caller);
    void promptForLibraryUrl();
    void addFromUrl(const std::string& text);
    void startDownload(synth1x::host::LibraryUrl source);
    void cancelDownload();
    void importBanks(std::vector<std::string> paths);
    void startImport(std::function<std::vector<std::string>()> readFiles,
                     std::unique_ptr<synth1x::host::DownloadedLibraryFile> download = {});
    void reloadCatalog(bool refreshUrls = false);
    void showUnlinkMenu(iplug::igraphics::IControl* caller);
    void unlinkUrl(const synth1x::host::LibraryUrlSource& source, bool deleteFile);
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
    void populateProgramChoices(iplug::igraphics::IPopupMenu& choices, const std::string& id,
                                const std::array<std::string, synth1x::host::PatchCatalog::programCount>& assignments);
    void showProgramAssignments(iplug::igraphics::IControl*);
    void stepPatch(int direction);
    void notifyHostOfPatch();
    bool selectComparison(int slot);
    bool copyComparison(int source);
    enum class ComparisonAction { select, copy };
    bool changeComparison(int slot, ComparisonAction action);
    enum class PresetAction { save, saveAs, exportCopy, rename };
    void promptForRename(const synth1x::host::CatalogPatch& selected);
    void startRename(const synth1x::host::CatalogPatch& original, const std::string& name, uint64_t generation);
    void savePreset(PresetAction action);
    void showSaveMenu(iplug::igraphics::IControl*);
    std::string presetText(const std::string& name, uint64_t generation, synth1x::host::PresetBrowserState* snapshot);
    void writePreset(const std::filesystem::path&, bool confirm,
                     const synth1x::host::CatalogPatch* source = nullptr,
                     std::optional<std::string> exportText = std::nullopt);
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
        std::unique_ptr<synth1x::host::DownloadedLibraryFile> downloaded;
        std::string error, status;
        uint64_t generation = 0;
        std::string savedId, savedName, replacedId;
        std::array<double,synth1x::host::ProcessorBridge::parameterCount> savedBaseline{};
    };
    void applyLibraryJob(LibraryJob result);
    std::filesystem::path configuredLibraryRoot();
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
    // Members are destroyed in reverse order. Join the library worker before
    // releasing its folder, even if the editor closed while it was running.
    synth1x::host::MacLibraryAccess macLibrary;
#endif
    std::future<LibraryJob> libraryJob;
    std::shared_ptr<std::atomic<bool>> activeDownload;
    synth1x::editor::LibraryOperation libraryOperation=synth1x::editor::LibraryOperation::scan;
    std::shared_ptr<ImportPrompt> importPrompt;
    bool conflictShown = false;
    std::unique_ptr<iplug::igraphics::IPopupMenu> libraryMenu, conflictMenu, saveMenu;
    synth1x::host::ProcessorBridge processor;
    synth1x::host::PatchComparison comparison;
    bool prepared = false;
    synth1x::host::PatchCatalog catalog {configuredLibraryRoot()};
    synth1x::host::CatalogFilter libraryFilter;
    bool catalogLoaded = false;
    bool catalogReloadPending = false, unlinkMenuPending = false;
    std::atomic<int> pendingMidiProgram {-1};
    int waitingMidiProgram = -1;
    bool midiProgramScanRequested = false;
    std::string selectedPatchId,keyboardPatchId;
    double resultOffset = 0;
    int page = 0;
    std::string currentPatch = "Init";
    std::string browserStatus;
    std::unique_ptr<iplug::igraphics::IPopupMenu> presetMenu;
    std::shared_ptr<int> dialogLifetime;
    std::atomic<bool> stateRestored {false};
};
