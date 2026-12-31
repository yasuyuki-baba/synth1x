#include "host/PresetFiles.h"
#include "host/LibraryFiles.h"
#include "host/PresetSession.h"
#include "host/PatchCatalog.h"
#include <algorithm>
#include "support/BankFiles.h"
#include <gtest/gtest.h>
#include "patch/PatchFormat.h"
#include "patch/PatchLoader.h"
#include <fstream>
#include <limits>
#include <iterator>
using namespace synth1x::host;
namespace fs = std::filesystem;
namespace
{
const std::string patch = "Owned bass\nver=113\n0,1\n19,90\n35,25\n";
void write(const fs::path &p, const std::string &s = patch)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
const ResolveConflict keep = [](const auto &) { return ConflictChoice{}; };
} // namespace
TEST(PresetFiles, ExportPreservesTheEditedSnapshotAndDoesNotRegisterTheCopy)
{
    testfiles::Directory library, destination;
    write(library.path / "Bass.sy1");
    PresetFiles files(library.path);
    std::string error;
    ASSERT_TRUE(files.scan(error)) << error;
    ASSERT_EQ(files.entries().size(), 1u);
    ProcessorBridge processor;
    ASSERT_TRUE(processor.loadPatch(files.entries().front().text, error)) << error;
    processor.setNormalizedValue(19, 0.51);
    const auto snapshot = processor.savePatch();
    processor.setNormalizedValue(19, 0.88);
    const auto copy = destination.path / "Copy.SY1";
    ASSERT_TRUE(files.exportCopy(copy, snapshot, false, error)) << error;
    const auto text = readLibraryFile(copy, 65536);
    EXPECT_EQ(text, snapshot);
    EXPECT_NE(text.find("ver=200"), std::string::npos);
    EXPECT_EQ(synth1x::parseContinuousPatch(text).name, "Owned bass");
    EXPECT_EQ(readLibraryFile(library.path / "Bass.sy1", 65536), patch);
    EXPECT_FALSE(files.exportCopy(copy, processor.savePatch(), false, error));
    EXPECT_FALSE(files.exportCopy(copy, "Bad\nver=999\n0,0\n", true, error));
    EXPECT_FALSE(files.exportCopy(destination.path / "Other.zip", snapshot, true, error));
    EXPECT_FALSE(files.exportCopy("Relative.sy1", snapshot, true, error));
    EXPECT_EQ(readLibraryFile(copy, 65536), snapshot);
    ASSERT_TRUE(files.exportCopy(copy, processor.savePatch(), true, error)) << error;
    EXPECT_EQ(readLibraryFile(copy, 65536), processor.savePatch());
    ASSERT_TRUE(files.scan(error)) << error;
    ASSERT_EQ(files.entries().size(), 1u);
    EXPECT_EQ(files.entries().front().text, patch);
}

TEST(PresetFiles, OversizedLibrariesCanShrinkInStepsWithoutIncreasingEitherExcess)
{
    constexpr auto count = LibrarySize::maximumPatches;
    constexpr auto bytes = LibrarySize::maximumBytes;
    const LibrarySize old{150000, 1000};
    EXPECT_TRUE(old.allowsWrite({100001, 1100}));
    EXPECT_FALSE(old.allowsWrite({150000, 900}));
    EXPECT_FALSE(old.allowsWrite({100001, bytes + 1}));
    const LibrarySize both{count + 10, bytes + 10};
    EXPECT_TRUE(both.allowsWrite({count + 10, bytes + 9}));
    EXPECT_TRUE(both.allowsWrite({count, bytes}));
    EXPECT_FALSE(both.allowsWrite({count + 11, bytes}));
    EXPECT_FALSE(both.allowsWrite({count, bytes + 11}));
    EXPECT_FALSE(both.allowsWrite(both));
    const LibrarySize full{count, bytes};
    EXPECT_FALSE(full.allowsWrite({count + 1, bytes - 1}));
    EXPECT_FALSE(full.allowsWrite({count - 1, bytes + 1}));
}

TEST(PresetFiles, OversizedCatalogRetainsLooseSoundsAndSkipsWholeBanksEvenFromCache)
{
    testfiles::Directory library;
    write(library.path / "Z.sy1");
    ASSERT_TRUE(testfiles::zip(library.path / "A.zip", {{"1.sy1", patch}, {"2.sy1", patch}}));
    PresetFiles files(library.path);
    std::string error;
    std::size_t reused = 0;
    // Simulate space consumed by the managed banks loaded before ordinary files.
    const LibrarySize twoSlots{LibrarySize::maximumPatches - 2, 0};
    ASSERT_TRUE(files.scan(error, false, &reused, twoSlots)) << error;
    ASSERT_EQ(files.entries().size(), 1u);
    EXPECT_EQ(files.entries().front().location, "Z.sy1");
    EXPECT_NE(files.scanWarning().find("A.zip"), std::string::npos);
    EXPECT_TRUE(fs::exists(library.path / "A.zip"));

    PresetImportResult selected;
    selected.collect(files.entries(), {files.directory() / "A.zip", files.directory() / "Z.sy1"},
                     !files.scanWarning().empty());
    EXPECT_EQ(selected.imported, 1u);
    EXPECT_EQ(selected.skipped, 1u);
    EXPECT_EQ(selected.ids, std::vector<std::string>{files.entries().front().id});
    ASSERT_EQ(selected.errors.size(), 1u);
    EXPECT_NE(selected.errors.front().find("A.zip"), std::string::npos);

    const LibrarySize exact{LibrarySize::maximumPatches - 3, LibrarySize::maximumBytes - 3 * patch.size()};
    ASSERT_TRUE(files.scan(error, false, &reused, exact)) << error;
    EXPECT_EQ(files.entries().size(), 3u);
    EXPECT_TRUE(files.scanWarning().empty());
    ASSERT_TRUE(files.scan(error, false, &reused, {0, exact.bytes + 1})) << error;
    ASSERT_EQ(files.entries().size(), 1u);
    EXPECT_EQ(files.entries().front().location, "Z.sy1");
    EXPECT_NE(files.scanWarning().find("A.zip"), std::string::npos);
    ASSERT_TRUE(files.scan(error, false, &reused)) << error;
    EXPECT_EQ(files.entries().size(), 3u);
    EXPECT_EQ(reused, 1u);
    EXPECT_TRUE(files.scanWarning().empty());
}

TEST(PresetFiles, RecursiveScanFeedsCatalogSearchWithOriginalPathsAndErrors)
{
    testfiles::Directory d;
    write(d.path / "Bass" / "10.sy1");
    write(d.path / "Bass" / "2.sy1");
    write(d.path / "bad.sy1", "Bad\nver=999\n0,0\n");
    write(d.path / "broken.zip", "not zip");
    write(d.path / "ignored.md");
    write(d.path / ".patch-write-1-0" / "Ignored.sy1");
    write(d.path / ".synth2-write-1-0" / "Ignored.sy1");
    ASSERT_TRUE(testfiles::zip(d.path / "Bank.zip",
                               {{"日本語/Lead.sy1", "Bright lead\nver=113\n0,0\n"}, {"a  -  b.sy1", patch}}));
    PresetFiles library(d.path);
    std::string error;
    ASSERT_TRUE(library.scan(error)) << error;
    ASSERT_EQ(library.entries().size(), 6u);
    PatchCatalog catalog(d.path);
    ASSERT_TRUE(catalog.reload(error)) << error;
    auto matches = catalog.search({"BASS/ owned"});
    ASSERT_EQ(matches.size(), 2u);
    EXPECT_TRUE(catalog.patches()[matches[0]].location.ends_with("2.sy1"));
    EXPECT_TRUE(catalog.patches()[matches[1]].location.ends_with("10.sy1"));
    auto zip = catalog.search({"日本語 bright"});
    ASSERT_EQ(zip.size(), 1u);
    EXPECT_EQ(catalog.patches()[zip[0]].archiveEntry, "日本語/Lead.sy1");
    auto spaced = catalog.search({"a  -  b.sy1"});
    ASSERT_EQ(spaced.size(), 1u);
    EXPECT_EQ(catalog.patches()[spaced[0]].archiveEntry, "a  -  b.sy1");
    int invalid = 0;
    for (auto &item : library.entries())
        invalid += !item.error.empty();
    EXPECT_EQ(invalid, 2);
}
TEST(PresetFiles, ArchiveReplaceRequiresAtLeastOneReadableSound)
{
    testfiles::Directory library, source;
    const auto target = library.path / "Bank.zip", incoming = source.path / "Bank.zip";
    ASSERT_TRUE(testfiles::zip(target, {{"A.sy1", patch}, {"B.sy1", patch}}));
    const auto original = readLibraryFile(target, PatchLibrary::maximumBankBytes);
    PresetFiles files(library.path);
    const ResolveConflict replace = [](const auto&) { return ConflictChoice{FileConflict::replace}; };
    const auto expectRejected = [&] {
        const auto result = files.import(incoming, replace);
        EXPECT_FALSE(result.errors.empty());
        EXPECT_EQ(result.imported, 0u);
        EXPECT_TRUE(result.ids.empty());
        EXPECT_EQ(readLibraryFile(target, PatchLibrary::maximumBankBytes), original);
        EXPECT_EQ(files.entries().size(), 2u);
    };
    write(incoming, "Broken");
    expectRejected();
    const std::string badHeader = "Bad\nver=113\n=Code\n19,12\n";
    ASSERT_TRUE(testfiles::zip(incoming, {{"1.sy1", badHeader}, {"2.sy1x.xml", "<broken/>"}}));
    expectRejected();

    ASSERT_TRUE(testfiles::zip(incoming, {{"1.sy1", badHeader}, {"2.sy1", patch}}));
    const auto mixed = files.import(incoming, replace);
    EXPECT_EQ(mixed.imported, 1u);
    EXPECT_EQ(mixed.errors.size(), 1u);
    ASSERT_EQ(files.entries().size(), 2u);
    EXPECT_FALSE(files.entries()[0].error.empty());
    EXPECT_TRUE(files.entries()[1].error.empty());
    EXPECT_EQ(files.entries()[1].text, patch);
}

TEST(PresetFiles, ZipImportStaysOneFileAndFiltersExactlyThisImport)
{
    testfiles::Directory source, destination;
    auto zip = source.path / "Bank.zip";
    ASSERT_TRUE(testfiles::zip(zip, {{"a.sy1", patch}, {"b.sy1", patch}}));
    write(destination.path / "existing.sy1");
    PresetFiles library(destination.path);
    auto result = library.import(zip, keep);
    EXPECT_TRUE(result.errors.empty());
    EXPECT_EQ(result.imported, 1u);
    ASSERT_EQ(result.ids.size(), 2u);
    EXPECT_TRUE(fs::exists(destination.path / "Bank.zip"));
    EXPECT_FALSE(fs::exists(destination.path / "a.sy1"));
    PatchCatalog catalog(destination.path);
    std::string error;
    ASSERT_TRUE(catalog.reload(error)) << error;
    CatalogFilter filter;filter.registeredOnly = true;filter.registeredIds = result.ids;
    EXPECT_EQ(catalog.search(filter).size(), 2u);
    EXPECT_EQ(catalog.search({}).size(), 3u);
    auto again = library.import(destination.path / "Bank.zip", keep);
    EXPECT_EQ(again.ids, result.ids);
    EXPECT_FALSE(fs::exists(destination.path / "Bank (2).zip"));
}
TEST(PresetFiles, FileConflictsKeepBothSkipAndReplace)
{
    testfiles::Directory source, destination;
    write(source.path / "Bass.sy1");
    write(destination.path / "Bass.sy1", "Original\nver=113\n0,0\n");
    PresetFiles library(destination.path);
    auto a = library.import(source.path / "Bass.sy1", keep);
    EXPECT_EQ(a.imported, 1u);
    EXPECT_TRUE(fs::exists(destination.path / "Bass (2).sy1"));
    auto b = library.import(source.path / "Bass.sy1",
                            [](const auto &) { return ConflictChoice{FileConflict::skip}; });
    EXPECT_EQ(b.skipped, 1u);
    EXPECT_TRUE(b.ids.empty());
    auto c = library.import(source.path / "Bass.sy1",
                            [](const auto &) { return ConflictChoice{FileConflict::replace}; });
    EXPECT_EQ(c.imported, 1u);
    const auto found = std::find_if(library.entries().begin(), library.entries().end(),
        [](const auto& item) { return item.file.filename() == "Bass.sy1"; });
    ASSERT_NE(found, library.entries().end());
    EXPECT_EQ(found->text, patch);
}
TEST(PresetFiles, FolderHierarchyAndApplyToAllPreserveOriginals)
{
    testfiles::Directory source, destination;
    auto folder = source.path / "Sounds";
    write(folder / "nested" / "a.sy1");
    write(folder / u8"音色.sy1");
    PresetFiles library(destination.path);
    EXPECT_EQ(library.import(folder, keep).imported, 2u);
    int prompts = 0;
    auto result = library.import(folder,
                                 [&](const auto &)
                                 {
                                     ++prompts;
                                     return ConflictChoice{FileConflict::keepBoth, true};
                                 });
    EXPECT_EQ(prompts, 1);
    EXPECT_EQ(result.imported, 2u);
    EXPECT_TRUE(fs::exists(destination.path / "Sounds/nested/a (2).sy1"));
    EXPECT_TRUE(fs::exists(folder / "nested/a.sy1"));
    EXPECT_TRUE(fs::exists(destination.path / "Sounds" / u8"音色 (2).sy1"));
}
TEST(PresetFiles, SavesConfinePathsAndDoNotTruncateOnFailure)
{
    testfiles::Directory d, outside;
    PresetFiles library(d.path);
    std::string id, error;
    ASSERT_TRUE(library.save("nested/New.sy1", patch, false, id, error)) << error;
    EXPECT_FALSE(library.save("nested/New.sy1", "Other\nver=113\n0,0\n", false, id, error));
    EXPECT_EQ(library.entries()[0].text, patch);
    EXPECT_FALSE(library.save("../escape.sy1", patch, false, id, error));
    EXPECT_FALSE(fs::exists(d.path.parent_path() / "escape.sy1"));
    std::error_code ec;
    fs::create_directory_symlink(outside.path, d.path / "link", ec);
    if (!ec)
        EXPECT_FALSE(library.save("link/escape.sy1", patch, false, id, error));
    EXPECT_FALSE(library.save("nested/New.sy1", "Bad\nver=999\n0,0\n", true, id, error));
    EXPECT_EQ(library.entries()[0].text, patch);
}
TEST(PresetFiles, BrowserRecallRetainsBaselineAndDoesNotLoadExternalFiles)
{
    ProcessorBridge p;
    std::string error;
    ASSERT_TRUE(p.loadPatch(patch, error));
    PresetBrowserState state;
    state.capture(p);
    state.query = "bass warm";
    state.bankId = "Bank.zip";
    state.tag = "Pad";
    state.favoritesOnly = true;
    state.page = 2;
    state.selectedId = "8:Bank.zipa.sy1";
    state.patchName = "Owned & bass";
    state.restricted = true;
    state.importedIds = {state.selectedId};
    state.scroll = 13;
    EXPECT_FALSE(state.modified(p));
    auto old = p.normalizedValue(19);
    p.setNormalizedValue(19, .25);
    EXPECT_TRUE(state.modified(p));
    auto audioState = p.saveState();
    auto browserState = state.serialize();
    ProcessorBridge recalled;
    recalled.restoreState(audioState.data(), audioState.size());
    PresetBrowserState restored;
    ASSERT_TRUE(PresetBrowserState::deserialize(browserState, restored));
    EXPECT_EQ(restored.query, state.query);
    EXPECT_EQ(restored.bankId, state.bankId);
    EXPECT_EQ(restored.tag, state.tag);
    EXPECT_TRUE(restored.favoritesOnly);
    EXPECT_EQ(restored.page, 2);
    EXPECT_EQ(restored.selectedId, state.selectedId);
    EXPECT_EQ(restored.patchName, state.patchName);
    EXPECT_EQ(restored.scroll, 13);
    EXPECT_EQ(restored.importedIds, state.importedIds);
    EXPECT_TRUE(restored.modified(recalled));
    recalled.setNormalizedValue(19, old);
    EXPECT_FALSE(restored.modified(recalled));
    EXPECT_EQ(state.baseline, restored.baseline);
    auto before = restored.serialize();
    EXPECT_FALSE(PresetBrowserState::deserialize("<browser version='1'/>", restored));
    EXPECT_EQ(before, restored.serialize());
}
TEST(PresetFiles, SavesCurrentFormatWithoutLosingFractionalControlsOrMasterGain)
{
    testfiles::Directory d;
    PresetFiles files(d.path);
    ProcessorBridge processor, recalled;
    std::string error, id;
    ASSERT_TRUE(processor.loadPatch(patch, error));
    processor.setNormalizedValue(19, .253);
    processor.setNormalizedValue(128, .37);
    const auto state = processor.saveState();
    const auto text = processor.savePatch();
    ASSERT_TRUE(files.save("Fractional.sy1", text, false, id, error)) << error;
    EXPECT_EQ(state, processor.saveState());
    ASSERT_TRUE(recalled.loadPatch(text, error)) << error;
    EXPECT_NEAR(processor.normalizedValue(19), recalled.normalizedValue(19), 1e-7);
    EXPECT_NEAR(processor.normalizedValue(128), recalled.normalizedValue(128), 1e-7);
    EXPECT_TRUE(synth1x::isContinuousPatch(text));
}
TEST(PresetFiles, SessionV2AndLegacyV1RestoreTransactionally)
{
    ProcessorBridge p, recalled;
    std::string error;
    ASSERT_TRUE(p.loadPatch(patch, error));
    PresetBrowserState browser;
    browser.capture(p);
    browser.query = "Owned";
    browser.restricted = true;
    browser.importedIds = {"3:a.s"};
    browser.patchName = "Edited";
    p.setNormalizedValue(19, .5);
    auto state = savePresetSession(p, browser);
    PresetBrowserState restored;
    EXPECT_EQ(restorePresetSession(state.data(), state.size(), recalled, restored), state.size());
    EXPECT_EQ(p.saveState(), recalled.saveState());
    EXPECT_EQ(restored.serialize(), browser.serialize());
    EXPECT_TRUE(restored.modified(recalled));
    const auto sound = recalled.saveState();
    const auto view = restored.serialize();
    for (std::size_t length : {0u, 8u, 12u, static_cast<unsigned>(state.size() - 1)})
    {
        EXPECT_EQ(restorePresetSession(state.data(), length, recalled, restored), -1);
        EXPECT_EQ(sound, recalled.saveState());
        EXPECT_EQ(view, restored.serialize());
    }
    auto invalid = state;
    invalid[12] = 0;
    EXPECT_EQ(restorePresetSession(invalid.data(), invalid.size(), recalled, restored), -1);
    EXPECT_EQ(sound, recalled.saveState());
    EXPECT_EQ(view, restored.serialize());
    auto legacy = state;
    legacy[4] = 1;
    uint32_t n = uint32_t(legacy[8]) | (uint32_t(legacy[9]) << 8) | (uint32_t(legacy[10]) << 16) |
                 (uint32_t(legacy[11]) << 24);
    legacy.resize(12 + n);
    EXPECT_EQ(restorePresetSession(legacy.data(), legacy.size(), recalled, restored), legacy.size());
    EXPECT_EQ(sound, recalled.saveState());
    EXPECT_EQ(restored.patchName, p.currentPatchName());
    EXPECT_FALSE(restored.modified(recalled));
}
TEST(PresetFiles, InstancesKeepSeparateBrowserStateAndScanningDoesNotChangeSound)
{
    ProcessorBridge a, b;
    std::string error;
    ASSERT_TRUE(a.loadPatch(patch, error));
    ASSERT_TRUE(b.loadPatch(patch, error));
    PresetBrowserState x, y;
    x.capture(a);
    y.capture(b);
    x.query = "Bass";
    y.query = "Lead";
    a.setNormalizedValue(19, .25);
    EXPECT_TRUE(x.modified(a));
    EXPECT_FALSE(y.modified(b));
    testfiles::Directory d;
    write(d.path / "Gone.sy1");
    PresetFiles library(d.path);
    ASSERT_TRUE(library.scan(error));
    auto before = a.saveState();
    fs::remove(d.path / "Gone.sy1");
    ASSERT_TRUE(library.scan(error));
    EXPECT_TRUE(library.entries().empty());
    EXPECT_EQ(before, a.saveState());
    EXPECT_EQ(y.query, "Lead");
}

TEST(PresetFiles, MultipleSelectedTagsSurviveSessionRecallAndLegacyTagStillLoads) {
    synth1x::host::ProcessorBridge source,restored;
    synth1x::host::PresetBrowserState browser;browser.capture(source);
    browser.selectedTags={"Pad","FM","My own"};
    const auto bytes=synth1x::host::savePresetSession(source,browser);
    synth1x::host::PresetBrowserState recalled;
    ASSERT_GT(synth1x::host::restorePresetSession(bytes.data(),static_cast<int>(bytes.size()),restored,recalled),0);
    EXPECT_EQ(recalled.selectedTags,browser.selectedTags);
    EXPECT_EQ(recalled.tag,"Pad"); // Compatibility hint for older readers.
    browser.selectedTags.clear();browser.tag="Old tag";
    ASSERT_TRUE(synth1x::host::PresetBrowserState::deserialize(browser.serialize(),recalled));
    EXPECT_EQ(recalled.tag,"Old tag");EXPECT_TRUE(recalled.selectedTags.empty());
}

TEST(EditorZoomPreferences, PersistsExactScaleAndFallsBackForInvalidValues)
{
    testfiles::Directory settings;
    EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.f);
    std::string error;
    for (float scale : {0.5f, 1.255f, 4.f})
    {
        ASSERT_TRUE(PresetFiles::saveDefaultEditorScale(settings.path, scale, error)) << error;
        EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), scale);
    }
    EXPECT_FALSE(PresetFiles::saveDefaultEditorScale(settings.path,
        std::numeric_limits<float>::quiet_NaN(), error));
    EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 4.f);

    for (const auto* malformed : {"", "nan", "0.49", "4.01", "1.25 garbage", "1,25"})
    {
        write(settings.path / "settings.xml",
              std::string("<Settings version=\"1\" editorScale=\"") + malformed + "\"/>");
        EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.f) << malformed;
    }
}

TEST(UserSettings, SynthSectionTabsAreOptInAndIndependentOfZoomAndLibrary)
{
    testfiles::Directory settings;
    EXPECT_FALSE(PresetFiles::loadSynthSectionTabs(settings.path));
    EXPECT_FALSE(fs::exists(settings.path / "settings.xml"));
    write(settings.path / "settings.xml", R"(<Settings version="1" synthSectionTabs="invalid"/>)");
    EXPECT_FALSE(PresetFiles::loadSynthSectionTabs(settings.path));

    std::string error;
    const auto library = settings.path / "Sounds";
    ASSERT_TRUE(PresetFiles::saveSynthSectionTabs(settings.path, true, error)) << error;
    ASSERT_TRUE(PresetFiles::configureDirectory(library, error, settings.path)) << error;
    ASSERT_TRUE(PresetFiles::saveDefaultEditorScale(settings.path, 1.25f, error)) << error;
    EXPECT_TRUE(PresetFiles::loadSynthSectionTabs(settings.path));
    ASSERT_TRUE(PresetFiles::saveSynthSectionTabs(settings.path, false, error)) << error;
    EXPECT_FALSE(PresetFiles::loadSynthSectionTabs(settings.path));
    EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.25f);
    EXPECT_EQ(PresetFiles::configuredDirectory(settings.path), fs::weakly_canonical(library));
}

TEST(UserSettings, ReadsLegacyLibraryLocationAndMigratesItWhenSavingZoom)
{
    testfiles::Directory settings;
    const auto folder = settings.path / fs::path(u8"Sounds & Café");
    auto folderText = folder.generic_u8string();
    write(settings.path / "preset-directory", std::string(folderText.begin(), folderText.end()));
    EXPECT_EQ(PresetFiles::configuredDirectory(settings.path), folder);
    EXPECT_FALSE(fs::exists(settings.path / "settings.xml"));

    std::string error;
    ASSERT_TRUE(PresetFiles::saveDefaultEditorScale(settings.path, 1.255f, error)) << error;
    EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.255f);
    ASSERT_TRUE(fs::remove(settings.path / "preset-directory"));
    EXPECT_EQ(PresetFiles::configuredDirectory(settings.path), folder);

    const auto nextFolder = settings.path / "Other Sounds";
    ASSERT_TRUE(PresetFiles::configureDirectory(nextFolder, error, settings.path)) << error;
    EXPECT_EQ(PresetFiles::configuredDirectory(settings.path), fs::weakly_canonical(nextFolder));
    EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.255f);
}

TEST(UserSettings, PreservesOtherXmlValuesAndRetainsUnreadableFiles)
{
    testfiles::Directory settings;
    const auto file = settings.path / "settings.xml";
    write(file, "<Settings version=\"1\" futureFlag=\"enabled\"><FuturePreference/></Settings>");
    std::string error;
    ASSERT_TRUE(PresetFiles::saveDefaultEditorScale(settings.path, 1.5f, error)) << error;
    std::ifstream current(file);
    const std::string xml((std::istreambuf_iterator<char>(current)), {});
    current.close();
    EXPECT_NE(xml.find("futureFlag=\"enabled\""), std::string::npos);
    EXPECT_NE(xml.find("<FuturePreference"), std::string::npos);

    for (const std::string bad : {"<Settings", "<Settings version=\"2\"/>"})
    {
        write(file, bad);
        EXPECT_EQ(PresetFiles::loadDefaultEditorScale(settings.path), 1.f);
        EXPECT_FALSE(PresetFiles::saveDefaultEditorScale(settings.path, 1.25f, error));
        EXPECT_FALSE(PresetFiles::loadSynthSectionTabs(settings.path));
        EXPECT_FALSE(PresetFiles::saveSynthSectionTabs(settings.path, true, error));
        std::ifstream preserved(file);
        EXPECT_EQ(std::string(std::istreambuf_iterator<char>(preserved), {}), bad);
    }
}

TEST(PresetFiles, XmlSaveExportAndArchiveCachePreserveTheSound)
{
    testfiles::Directory library, destination;
    ProcessorBridge processor;
    std::string id, error;
    ASSERT_TRUE(processor.loadPatch(patch, error));
    const auto plain = processor.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(plain));
    PresetFiles files(library.path);
    write(library.path / "Other.xml", xml);
    write(library.path / "Palette.xml", "<Palette/>");
    EXPECT_FALSE(files.exportCopy(library.path / "Palette.xml", xml, true, error));
    EXPECT_EQ(readLibraryFile(library.path / "Palette.xml", 65536), "<Palette/>");
    ASSERT_TRUE(files.save("New.sy1x.xml", xml, false, id, error)) << error;
    ASSERT_EQ(files.entries().size(), 1u);
    EXPECT_EQ(files.entries().front().text, xml);
    EXPECT_EQ(readLibraryFile(library.path / "New.sy1x.xml", 65536), xml);
    const auto invalid = destination.path / "New.sy1x.xml";
    for (const auto& bad : {plain, std::string("<Synth1XPatch/>")})
    {
        write(invalid, bad);
        const auto result = files.import(invalid, [](const auto&) {
            return ConflictChoice{FileConflict::replace};
        });
        EXPECT_FALSE(result.errors.empty());
        EXPECT_EQ(readLibraryFile(library.path / "New.sy1x.xml", 65536), xml);
    }
    const auto copy = destination.path / "Sound.Sy1X";
    EXPECT_TRUE(files.exportCopy(copy, xml, false, error)) << error;
    EXPECT_FALSE(files.exportCopy(copy, plain, true, error));
    EXPECT_FALSE(files.exportCopy(copy, "<Synth1XPatch/>", true, error));
    EXPECT_FALSE(files.exportCopy(destination.path / "Sound.sy1", xml, true, error));
    EXPECT_EQ(readLibraryFile(copy, 65536), xml);
    ASSERT_TRUE(testfiles::zip(library.path / "Bank.zip", {{"1.sy1", patch}, {"2.sy1x", xml},
                                                          {"3.sy1x.xml", "Invalid XML"}}));
    for (std::size_t pass = 0; pass < 2; ++pass)
    {
        std::size_t reused = 0;
        ASSERT_TRUE(files.scan(error, false, &reused)) << error;
        EXPECT_EQ(reused, pass);
        ASSERT_EQ(files.entries().size(), 4u);
        EXPECT_EQ(files.entries()[1].name, "Owned bass");
        EXPECT_EQ(files.entries()[1].text, xml);
        EXPECT_EQ(files.entries()[1].archiveEntry, "2.sy1x");
        EXPECT_FALSE(files.entries()[2].error.empty());
    }
}

TEST(PresetFiles, KeepBothPreservesTheFullSuffixAndOnlyChangesTheStem)
{
    testfiles::Directory library, other;
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch()));
    const auto name = "Pad.v2.Sy1X.XML";
    EXPECT_EQ(libraryStem(name), "Pad.v2");
    EXPECT_EQ(libraryStem("Pad.v2.sy1x"), "Pad.v2");
    write(other.path / name, xml);
    write(library.path / name, xml);
    write(library.path / "Pad.v2 (2).Sy1X.XML", xml);
    PresetFiles files(library.path);
    auto imported = files.import(other.path / name, [](const auto&) {
        return ConflictChoice{FileConflict::keepBoth};
    });
    EXPECT_TRUE(imported.errors.empty());
    EXPECT_EQ(files.entries().size(), 3u);
    EXPECT_EQ(readLibraryFile(library.path / "Pad.v2 (3).Sy1X.XML", 65536), xml);
}
