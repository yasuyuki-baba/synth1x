#include "patch/PatchFormat.h"
#include "host/ProcessorBridge.h"
#include "host/LibraryUrl.h"
#include "host/LibraryUrlCache.h"
#include "../Synth1X/editor/LibraryDownload.h"
#include "host/LibraryFiles.h"
#include "host/PatchCatalog.h"
#include "support/BankFiles.h"
#include <gtest/gtest.h>
#include <chrono>

using namespace synth1x::host;
namespace fs = std::filesystem;
namespace
{
const std::string patch = "Owned lead\nver=113\n19,93\n";
}

TEST(LibraryUrl, EnforcesTheByteLimitDuringStreamingAndStopsOnCancel)
{
    using synth1x::editor::native::LibraryDownload;
    std::atomic<bool> stop{false};
    LibraryDownload batch("https://example.org/Pads.zip", 5, stop);
    EXPECT_TRUE(batch.append("123", 3));
    EXPECT_TRUE(batch.append("45", 2));
    EXPECT_FALSE(batch.append("6", 1));
    EXPECT_EQ(batch.bytes, "12345");
    EXPECT_FALSE(batch.error.empty());

    LibraryDownload cancelled("https://example.org/Lead.sy1", 32, stop);
    cancelled.cancelled.store(true);
    EXPECT_FALSE(cancelled.append("patch", 5));
    EXPECT_TRUE(cancelled.bytes.empty());
}

TEST(LibraryUrl, KeepsTheQueryOutOfTheFilenameAndStripsTheFragment)
{
    const auto source = parseLibraryUrl("HTTPS://example.org:8443/音/Lead%20%2B%20Pad.SY1?key=a+b%2Fc#ignore.zip");
    EXPECT_EQ(source.url, "https://example.org:8443/%E9%9F%B3/Lead%20%2B%20Pad.SY1?key=a+b%2Fc");
    EXPECT_EQ(source.filename, "Lead + Pad.SY1");
    EXPECT_EQ(source.limit, PatchLibrary::maximumPatchBytes);
    EXPECT_EQ(parseLibraryUrl("https://example.org/Aux%20Pad.sy1").filename, "Aux Pad.sy1");
    for (const auto& ext : {".Zip", ".RAR", ".7z"})
    {
        const auto bank = parseLibraryUrl(std::string("https://example.org/%E9%9F%B3+") + ext);
        EXPECT_EQ(libraryPathUtf8(bank.filename), std::string("音+") + ext);
        EXPECT_EQ(bank.limit, PatchLibrary::maximumBankBytes);
    }
}

TEST(LibraryUrl, RejectsNonDirectLinksCredentialsBadEscapesAndUnsafeNames)
{
    for (const auto* url : {
        "file:///home/lead.sy1", "http://example.org/bank.zip", "https://", "https:///bank.zip",
        "https://example.org?next=/bank.zip", "https://example.org:65536/bank.zip",
        "https://user:pass@example.org/bank.zip", "https://example.org/download?file=bank.zip",
        "https://example.org/bank.zip/", "https://example.org/bank.txt#bank.zip",
        "https://example.org/Lead.xml?name=Lead.sy1x.xml", "https://example.org/Lead.sy1x.bak.xml",
        "https://example.org/..%2fbank.zip", "https://example.org/a%5Cbank.zip",
        "https://example.org/.hidden.zip", "https://example.org/C%3Afile.sy1",
        "https://example.org/CON.zip", "https://example.org/lPt1.bank.zip",
        "https://example.org/COM%C2%B9.sy1x.xml",
        "https://example.org/one two.zip", "https://example.org/%xx.zip", "https://example.org/%ff.zip",
        "https://example.org/test.sy1?a=%0d%0a", "https://example.org/bad%00file.zip"})
        EXPECT_THROW(parseLibraryUrl(url), std::runtime_error) << url;
}

TEST(LibraryUrl, ConflictsUseTheExistingCatalogAndStagingIsTemporary)
{
    testfiles::Directory library;
    PatchCatalog catalog(library.path);
    PresetImportResult result;
    const auto source = parseLibraryUrl("https://example.org/Lead.sy1?sig=secret");
    fs::path staging;
    {
        DownloadedLibraryFile first(source, patch), second(source, "Alternate\n19,45\n");
        staging = first.path().parent_path();
        EXPECT_NE(second.path().parent_path(), staging);
        ASSERT_TRUE(catalog.registerFiles(libraryPathUtf8(first.path()), {}, result));
        bool resolved = false;
        ASSERT_TRUE(catalog.registerFiles(libraryPathUtf8(second.path()), [&](const auto& path) {
            resolved = true;
            EXPECT_EQ(path.filename(), "Lead.sy1");
            return ConflictChoice{FileConflict::keepBoth};
        }, result));
        EXPECT_TRUE(resolved);
    }
    EXPECT_FALSE(fs::exists(staging));
    EXPECT_EQ(readLibraryFile(library.path / "Lead.sy1", source.limit), patch);
    EXPECT_EQ(readLibraryFile(library.path / "Lead (2).sy1", source.limit), "Alternate\n19,45\n");
}

TEST(LibraryUrl, RejectsBrokenDownloadsBeforeOfferingRegistration)
{
    const auto single = parseLibraryUrl("https://example.org/Lead.sy1");
    EXPECT_THROW(DownloadedLibraryFile(single, ""), std::runtime_error);
    EXPECT_THROW(DownloadedLibraryFile(single, "<html>Sign in</html>"), std::runtime_error);
    EXPECT_THROW(DownloadedLibraryFile(single, "Broken\nver=999\n19,93\n"), std::runtime_error);
    EXPECT_THROW(DownloadedLibraryFile(single, "Bad\nver=113\n=Code\n19,12\n"), std::runtime_error);
    EXPECT_THROW(DownloadedLibraryFile(single, std::string(single.limit + 1, 'x')), std::runtime_error);

    testfiles::Directory input;
    const auto bank = parseLibraryUrl("https://example.org/Kit.zip");
    EXPECT_THROW(DownloadedLibraryFile(bank, "Not an archive"), std::runtime_error);
    const auto zip = input.path / "Kit.zip";
    ASSERT_TRUE(testfiles::zip(zip, {{"readme.sy1", "Access denied"}}));
    EXPECT_THROW(DownloadedLibraryFile(bank, readLibraryFile(zip, bank.limit)), std::runtime_error);
    ASSERT_TRUE(testfiles::zip(zip, {{"Sounds/1.sy1", patch}}));
    const auto bytes = readLibraryFile(zip, bank.limit);
    DownloadedLibraryFile download(bank, bytes);
    EXPECT_EQ(readLibraryFile(download.path(), bank.limit), bytes);
}

namespace
{
const LibraryValidators validators{"W/\"first\"", "Sun, 06 Nov 1994 08:49:37 GMT"};
const std::string updatedPatch = "Updated lead\nver=113\n19,42\n";

class LibraryUrlRefresh : public testing::Test
{
protected:
    testfiles::Directory library, settings;
    LibraryUrlCache cache{library.path, settings.path};
    const LibraryUrl source = parseLibraryUrl("https://example.org/Lead.sy1?key=a%2Fb&x=1");
    const fs::path destination = fs::canonical(library.path) / "Lead (2).sy1";
    std::atomic<bool> cancelled{false};

    void SetUp() override
    {
        DownloadedLibraryFile download(source, patch, validators);
        cache.write(destination, patch, false, &download);
    }
};
}

TEST_F(LibraryUrlRefresh, ReopensOnlyForTheRegisteredLibraryAndKeepsUnmodifiedBytesInPlace)
{
    testfiles::Directory other;
    EXPECT_TRUE(LibraryUrlCache(other.path, settings.path).sources().empty());
    EXPECT_TRUE(LibraryUrlCache(library.path, other.path).sources().empty());
    LibraryUrlCache reopened(library.path, settings.path);
    fs::last_write_time(destination, fs::last_write_time(destination) - std::chrono::hours(24));
    const auto stamp = fs::last_write_time(destination);
    const auto result = reopened.refresh([&](const auto& link, const auto& headers) {
        EXPECT_EQ(link.url, source.url);
        EXPECT_EQ(headers, validators);
        return LibraryUrlResponse{{}, {}, true};
    }, cancelled);
    EXPECT_EQ(result.unchanged, 1u) << result.firstError;
    EXPECT_EQ(fs::last_write_time(destination), stamp);
    EXPECT_FALSE(fs::exists(library.path / source.filename));
    const auto links = reopened.sources();
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links.front().filename, destination.filename());
    EXPECT_EQ(links.front().validators, validators);
}

TEST_F(LibraryUrlRefresh, AResolvedBookmarkMovesLinksRefreshAndOverwriteProtectionTogether)
{
    const auto original = fs::canonical(library.path);
    const auto links = cache.sources();
    auto moved = library.path;
    moved += "-renamed";
    fs::rename(library.path, moved);
    library.path = moved;
    LibraryUrlCache restored(moved, settings.path);
    EXPECT_TRUE(restored.sources().empty());
    restored.restoreMovedLibrary(original);
    restored.restoreMovedLibrary(original); // A second instance resolved the same bookmark.
    EXPECT_TRUE(cache.sources().empty());
    EXPECT_EQ(restored.sources(), links);
    PatchCatalog catalog(moved, settings.path);
    std::string error;
    ASSERT_TRUE(catalog.reload(error)) << error;
    ASSERT_EQ(catalog.patches().size(), 1u);
    EXPECT_TRUE(catalog.linked(catalog.patches().front().file));
    const auto target = fs::canonical(moved) / destination.filename();
    EXPECT_THROW(restored.write(target, updatedPatch, true), std::runtime_error);
    const auto result = restored.refresh([&](const auto& link, const auto& headers) {
        EXPECT_EQ(link.url, source.url);
        EXPECT_EQ(headers, validators);
        return LibraryUrlResponse{updatedPatch, {}};
    }, cancelled);
    EXPECT_EQ(result.updated, 1u) << result.firstError;
    EXPECT_EQ(readLibraryFile(target, source.limit), updatedPatch);
}

TEST_F(LibraryUrlRefresh, MovingALibraryNeverOverwritesAnotherUrlList)
{
    testfiles::Directory other;
    LibraryUrlCache existing(other.path, settings.path);
    DownloadedLibraryFile download(source, updatedPatch);
    existing.write(fs::canonical(other.path) / source.filename, updatedPatch, false, &download);
    const auto before = cache.sources();
    const auto unrelated = existing.sources();
    EXPECT_THROW(existing.restoreMovedLibrary(fs::canonical(library.path)), std::runtime_error);
    EXPECT_EQ(cache.sources(), before);
    EXPECT_EQ(existing.sources(), unrelated);
}

TEST_F(LibraryUrlRefresh, RefetchesMissingFilesWithoutValidatorsAndCanDeleteTheCache)
{
    ASSERT_TRUE(fs::remove(destination));
    const auto missing = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{{}, {}, true};
    }, cancelled);
    EXPECT_EQ(missing.failed, 1u);
    EXPECT_FALSE(fs::exists(destination));
    const auto result = cache.refresh([](const auto&, const auto& headers) {
        EXPECT_EQ(headers, LibraryValidators{});
        return LibraryUrlResponse{updatedPatch, {"\"second\"", {}}};
    }, cancelled);
    ASSERT_EQ(result.updated, 1u) << result.firstError;
    EXPECT_EQ(readLibraryFile(destination, source.limit), updatedPatch);
    const auto links = cache.sources();
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links.front().validators.etag, "\"second\"");
    EXPECT_TRUE(links.front().validators.lastModified.empty());
    cache.unlink(links.front(), true);
    EXPECT_TRUE(cache.sources().empty());
    EXPECT_FALSE(fs::exists(destination));
}

TEST_F(LibraryUrlRefresh, ValidatorChangesNeedNoLibraryWriteAndCannotRecreateARemovedFile)
{
    const auto lock = library.path / ".library.lock";
    ASSERT_TRUE(fs::remove(lock));
    ASSERT_TRUE(fs::create_directory(lock)); // Any attempt to lock the library for writing would fail.
    const auto result = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{patch, {"second", {}}};
    }, cancelled);
    EXPECT_EQ(result.unchanged, 1u) << result.firstError;
    const auto links = cache.sources();
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links.front().validators.etag, "second");
    ASSERT_TRUE(fs::remove(lock));
    const auto removed = cache.refresh([&](const auto&, const auto&) {
        EXPECT_TRUE(fs::remove(destination));
        return LibraryUrlResponse{patch, {"third", {}}};
    }, cancelled);
    EXPECT_EQ(removed.failed, 1u);
    EXPECT_EQ(cache.sources(), links);
    EXPECT_FALSE(fs::exists(destination));
}

TEST_F(LibraryUrlRefresh, OfflineInvalidAndCancelledDownloadsKeepTheLastGoodCopy)
{
    const auto before = cache.sources();
    const auto offline = cache.refresh([](const auto&, const auto&) -> LibraryUrlResponse {
        throw std::runtime_error("Offline");
    }, cancelled);
    EXPECT_EQ(offline.failed, 1u);
    EXPECT_FALSE(offline.firstError.empty());
    const auto invalid = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{"<html>Sign in</html>", {"\"bad\"", {}}};
    }, cancelled);
    EXPECT_EQ(invalid.failed, 1u);
    const auto stopped = cache.refresh([&](const auto&, const auto&) {
        cancelled = true;
        return LibraryUrlResponse{updatedPatch, {}};
    }, cancelled);
    EXPECT_TRUE(cancelled);
    EXPECT_EQ(stopped.updated, 0u);
    EXPECT_EQ(cache.sources(), before);
    EXPECT_EQ(readLibraryFile(destination, source.limit), patch);
}

TEST_F(LibraryUrlRefresh, LocalEditsSurviveRefreshAndUnlink)
{
    const auto links = cache.sources();
    ASSERT_EQ(links.size(), 1u);
    std::string error;
    ASSERT_TRUE(writeLibraryFile(destination, updatedPatch, true, error)) << error;
    const auto result = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{patch, validators};
    }, cancelled);
    EXPECT_EQ(result.failed, 1u);
    EXPECT_THROW(cache.unlink(links.front(), true), std::runtime_error);
    cache.unlink(links.front(), false);
    EXPECT_TRUE(cache.sources().empty());
    EXPECT_EQ(readLibraryFile(destination, source.limit), updatedPatch);
}

TEST_F(LibraryUrlRefresh, UnlinkDuringDownloadAllowsLocalSaveAndDiscardsTheLateResponse)
{
    const auto links = cache.sources();
    ASSERT_EQ(links.size(), 1u);
    LibraryUrlCache other(library.path, settings.path);
    EXPECT_THROW(other.write(destination, updatedPatch, true), std::runtime_error);
    const auto result = cache.refresh([&](const auto&, const auto&) {
        other.unlink(links.front(), false);
        other.write(destination, updatedPatch, true);
        return LibraryUrlResponse{"Server version\n19,24\n", validators};
    }, cancelled);
    EXPECT_EQ(result.updated, 0u);
    EXPECT_TRUE(cache.sources().empty());
    EXPECT_EQ(readLibraryFile(destination, source.limit), updatedPatch);
}

TEST_F(LibraryUrlRefresh, NeverReplaysHeaderInjectionOrOversizedValidators)
{
    const auto result = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{updatedPatch, {"\"x\"\r\nInjected: value", std::string(8192, 'x')}};
    }, cancelled);
    ASSERT_EQ(result.updated, 1u) << result.firstError;
    const auto next = cache.refresh([](const auto&, const auto& headers) {
        EXPECT_EQ(headers, LibraryValidators{});
        return LibraryUrlResponse{updatedPatch, validators};
    }, cancelled);
    EXPECT_EQ(next.unchanged, 1u) << next.firstError;
    const auto links = cache.sources();
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links.front().validators, validators);
}

TEST(LibraryUrl, UpdatingAnArchivePreservesFavoriteTagsAndProgramByEntry)
{
    testfiles::Directory library, settings, input;
    LibraryUrlCache cache(library.path, settings.path);
    const auto bank = parseLibraryUrl("https://example.org/Bank.zip");
    const auto zip = input.path / bank.filename;
    ASSERT_TRUE(testfiles::zip(zip, {{"Pads/1.sy1", patch}}));
    const auto bytes = readLibraryFile(zip, bank.limit);
    DownloadedLibraryFile download(bank, bytes);
    PatchCatalog catalog(library.path / ".", settings.path);
    PresetImportResult registered;
    ASSERT_TRUE(catalog.registerBatch({}, {}, registered, &download));
    ASSERT_EQ(catalog.patches().size(), 1u);
    EXPECT_TRUE(catalog.linked(catalog.patches().front().file));
    CatalogFilter filter;
    filter.registeredOnly = true;
    filter.registeredIds = registered.ids;
    std::string error;
    const auto id = catalog.patches().front().id;
    ASSERT_TRUE(catalog.setFavorite(id, true, error)) << error;
    ASSERT_TRUE(catalog.setTags(id, "Live", error)) << error;
    ASSERT_TRUE(catalog.assignProgram(3, id, error)) << error;

    ASSERT_TRUE(testfiles::zip(zip, {{"Pads/1.sy1", updatedPatch}, {"Pads/2.sy1", patch}}));
    std::atomic<bool> cancelled{false};
    const auto result = cache.refresh([&](const auto&, const auto&) {
        return LibraryUrlResponse{readLibraryFile(zip, bank.limit), validators};
    }, cancelled);
    ASSERT_EQ(result.updated, 1u) << result.firstError;
    auto before = catalog;
    ASSERT_TRUE(catalog.reload(error)) << error;
    ASSERT_EQ(catalog.patches().size(), 2u);
    catalog.updateRegistration(filter, before);
    ASSERT_TRUE(filter.registeredOnly);
    EXPECT_EQ(catalog.search(filter).size(), 2u);
    const auto* current = catalog.findPatch(id);
    ASSERT_NE(current, nullptr);
    EXPECT_EQ(current->patch.text, updatedPatch);
    EXPECT_TRUE(current->favorite);
    EXPECT_EQ(current->tags, std::vector<std::string>{"Live"});
    EXPECT_EQ(catalog.readProgramAssignment(3, error), id);
}

TEST(LibraryUrl, RegistrationHonorsConflictsAndProtectsTheChosenCacheFromSave)
{
    testfiles::Directory library, settings;
    const auto source = parseLibraryUrl("https://example.org/Lead.sy1");
    DownloadedLibraryFile download(source, updatedPatch, validators);
    PatchCatalog catalog(library.path, settings.path);
    std::string id, error;
    ASSERT_TRUE(catalog.saveFile(source.filename, patch, false, id, error)) << error;
    PresetImportResult result;
    ASSERT_TRUE(catalog.registerBatch({}, [](const auto&) { return ConflictChoice{FileConflict::skip}; },
                                      result, &download));
    EXPECT_EQ(result.skipped, 1u);
    EXPECT_TRUE(catalog.urlSources().empty());
    ASSERT_TRUE(catalog.registerBatch({}, [](const auto&) { return ConflictChoice{FileConflict::keepBoth}; },
                                      result, &download));
    ASSERT_EQ(catalog.urlSources().size(), 1u);
    const auto file = catalog.urlSources().front().filename;
    EXPECT_EQ(file, "Lead (2).sy1");
    EXPECT_FALSE(catalog.saveFile(file, patch, true, id, error));
    EXPECT_FALSE(PresetFiles(library.path, settings.path).exportCopy(library.path / file, patch, true, error));
    EXPECT_NE(error.find("linked"), std::string::npos);
    ASSERT_TRUE(catalog.saveFile("My edit.sy1", patch, false, id, error)) << error;
    EXPECT_EQ(readLibraryFile(library.path / source.filename, source.limit), patch);
    EXPECT_EQ(readLibraryFile(library.path / file, source.limit), updatedPatch);
}

TEST_F(LibraryUrlRefresh, FailedSourceDoesNotBlockOtherUpdates)
{
    const auto other = parseLibraryUrl("https://example.org/Bass.sy1");
    DownloadedLibraryFile download(other, patch);
    const auto bass = destination.parent_path() / other.filename;
    cache.write(bass, patch, false, &download);
    const auto result = cache.refresh([&](const auto& link, const auto&) -> LibraryUrlResponse {
        if (link.url == source.url) throw std::runtime_error("Offline");
        return {updatedPatch, validators};
    }, cancelled);
    EXPECT_EQ(result.updated, 1u);
    EXPECT_EQ(result.failed, 1u);
    EXPECT_EQ(result.firstError.find("key="), std::string::npos);
    EXPECT_EQ(readLibraryFile(destination, source.limit), patch);
    EXPECT_EQ(readLibraryFile(bass, other.limit), updatedPatch);
}

namespace
{
auto numberedPatches(int count)
{
    std::vector<std::pair<std::string, std::string>> sounds;
    for (int i = 0; i < count; ++i)
        sounds.emplace_back(std::to_string(i) + ".sy1", patch);
    return sounds;
}

void fillLibrary(const fs::path& root, int tailSize)
{
    // Exercise the real quota with small copies of one bank and a partial tail.
    const auto full = root / "Full.zip";
    ASSERT_TRUE(testfiles::zip(full, numberedPatches(1000)));
    for (int i = 1; i < 99; ++i)
        fs::copy_file(full, root / (std::to_string(i) + ".zip"));
    auto sounds = numberedPatches(tailSize);
    sounds.emplace_back("last.txt", patch);
    ASSERT_TRUE(testfiles::zip(root / "Tail.zip", sounds));
}
}

TEST(LibraryUrl, FullLibraryAllowsReplacementButKeepsPreviousFileAndLinkWhenRefreshWouldOverflow)
{
    testfiles::Directory library, settings, input;
    LibraryUrlCache cache(library.path, settings.path);
    const auto bank = parseLibraryUrl("https://example.org/Kit.zip");
    const auto zip = input.path / bank.filename;
    const auto target = fs::canonical(library.path) / bank.filename;
    ASSERT_TRUE(testfiles::zip(zip, {{"A.sy1", patch}}));
    const auto original = readLibraryFile(zip, bank.limit);
    DownloadedLibraryFile download(bank, original, validators);
    cache.write(target, original, false, &download);
    const auto links = cache.sources();

    fillLibrary(library.path, 999);
    EXPECT_NO_THROW(cache.write(target, original, true, &download));
    EXPECT_THROW(cache.write(library.path / "Extra.sy1", patch, false), std::runtime_error);
    EXPECT_FALSE(fs::exists(library.path / "Extra.sy1"));

    ASSERT_TRUE(testfiles::zip(zip, {{"A.sy1", updatedPatch}, {"B.sy1", patch}}));
    std::atomic<bool> cancelled{false};
    const auto result = cache.refresh([&](const auto&, const auto&) {
        return LibraryUrlResponse{readLibraryFile(zip, bank.limit), {"new", ""}};
    }, cancelled);
    EXPECT_EQ(result.failed, 1u);
    EXPECT_NE(result.firstError.find("limit"), std::string::npos);
    EXPECT_EQ(cache.sources(), links);
    EXPECT_EQ(readLibraryFile(target, bank.limit), original);
}

TEST_F(LibraryUrlRefresh, RecountsBanksChangedByAnotherInstanceBetweenTwoDownloads)
{
    const auto bank = parseLibraryUrl("https://example.org/Kit.zip");
    const auto zip = destination.parent_path() / bank.filename;
    testfiles::Directory input;
    const auto expanded = input.path / bank.filename;
    ASSERT_TRUE(testfiles::zip(expanded, {{"A.sy1", patch}}));
    const auto original = readLibraryFile(expanded, bank.limit);
    DownloadedLibraryFile download(bank, original, validators);
    cache.write(zip, original, false, &download);
    fillLibrary(library.path, 997); // 99,999 sounds including both links.
    const auto local = library.path / "Tail.zip";
    const auto stamp = fs::last_write_time(local);
    ASSERT_TRUE(testfiles::zip(expanded, {{"A.sy1", patch}, {"B.sy1", patch}}));
    const auto result = cache.refresh([&](const auto& url, const auto&) {
        if (url.url == source.url) return LibraryUrlResponse{updatedPatch, validators};
        // A different writer changes an unrelated archive while the lock is released.
        auto sounds = numberedPatches(997);
        sounds.emplace_back("last.sy1", patch);
        const auto bytes = fs::file_size(local);
        EXPECT_TRUE(testfiles::zip(local, sounds));
        EXPECT_EQ(fs::file_size(local), bytes);
        fs::last_write_time(local, stamp);
        return LibraryUrlResponse{readLibraryFile(expanded, bank.limit), validators};
    }, cancelled);
    EXPECT_EQ(result.updated, 1u);
    EXPECT_EQ(result.failed, 1u);
    EXPECT_NE(result.firstError.find("limit"), std::string::npos);
    EXPECT_EQ(readLibraryFile(destination, source.limit), updatedPatch);
    EXPECT_EQ(readLibraryFile(zip, bank.limit), original);
}

TEST(LibraryUrl, XmlCacheKeepsDownloadedBytesAndRejectsInvalidRefresh)
{
    testfiles::Directory library, settings;
    ProcessorBridge processor;
    std::string error;
    ASSERT_TRUE(processor.loadPatch(patch, error));
    const auto plain = processor.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(plain));
    const auto source = parseLibraryUrl("https://example.org/Lead.SY1X%2Exml?test=1");
    EXPECT_EQ(source.filename, "Lead.SY1X.xml");
    EXPECT_EQ(source.limit, PatchLibrary::maximumPatchBytes);
    EXPECT_NO_THROW(validateLibraryDownload(parseLibraryUrl("https://example.org/Lead.sy1x"), xml));
    auto oversized = synth1x::parseContinuousPatch(plain);
    oversized.name.assign(PatchLibrary::maximumNameBytes + 1, 'a');
    EXPECT_THROW(validateLibraryDownload(source, synth1x::formatXmlPatch(oversized)), std::runtime_error);
    EXPECT_THROW(validateLibraryDownload(source, plain), std::runtime_error);
    EXPECT_THROW(validateLibraryDownload(source, "<html>Login</html>"), std::runtime_error);
    DownloadedLibraryFile download(source, xml);
    PatchCatalog catalog(library.path, settings.path);
    PresetImportResult imported;
    ASSERT_TRUE(catalog.registerBatch({}, {}, imported, &download));
    ASSERT_EQ(catalog.patches().size(), 1u);
    const auto& loaded = catalog.patches().front();
    EXPECT_TRUE(catalog.linked(loaded.file));
    EXPECT_EQ(loaded.patch.text, plain);
    EXPECT_EQ(readLibraryFile(loaded.file, source.limit), xml);
    std::atomic<bool> stop{false};
    LibraryUrlCache cache(library.path, settings.path);
    const auto bad = cache.refresh([](const auto&, const auto&) {
        return LibraryUrlResponse{"<Synth1XPatch/>", {}};
    }, stop);
    EXPECT_EQ(bad.failed, 1u);
    EXPECT_EQ(readLibraryFile(loaded.file, source.limit), xml);
    processor.setNormalizedValue(19, 0.257);
    const auto updated = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(processor.savePatch()));
    const auto good = cache.refresh([&](const auto&, const auto&) {
        return LibraryUrlResponse{updated, {}};
    }, stop);
    EXPECT_EQ(good.updated, 1u);
    EXPECT_EQ(readLibraryFile(loaded.file, source.limit), updated);
    ASSERT_TRUE(catalog.reload(error)) << error;
    ASSERT_EQ(catalog.patches().size(), 1u);
    EXPECT_EQ(catalog.patches().front().patch.text, processor.savePatch());
}

TEST(LibraryUrl, KeepBothNumbersTheStemAndRefreshesOnlyTheLinkedXmlPreset)
{
    testfiles::Directory library, settings;
    const auto root = fs::canonical(library.path);
    const auto source = parseLibraryUrl("https://example.org/Warm%20Pad.sy1x.xml");
    const auto local = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch()));
    DownloadedLibraryFile download(source, local);
    LibraryUrlCache cache(root, settings.path);
    EXPECT_THROW(cache.write(root / "Warm Pad.xml", local, false, &download), std::runtime_error);
    EXPECT_FALSE(fs::exists(root / "Warm Pad.xml"));

    PatchCatalog catalog(root, settings.path);
    std::string id, error;
    ASSERT_TRUE(catalog.saveFile(source.filename, local, false, id, error)) << error;
    PresetImportResult imported;
    ASSERT_TRUE(catalog.registerBatch({}, [](const auto&) { return ConflictChoice{FileConflict::keepBoth}; },
                                      imported, &download));
    ASSERT_EQ(catalog.urlSources().size(), 1u);
    const auto copy = root / "Warm Pad (2).sy1x.xml";
    EXPECT_EQ(catalog.urlSources().front().filename, copy.filename());
    ASSERT_EQ(catalog.patches().size(), 2u);
    auto updated = synth1x::parseXmlPatch(local);
    updated.name = "New pad";
    const auto xml = synth1x::formatXmlPatch(updated);
    std::atomic<bool> stop{false};
    const auto result = cache.refresh([&](const auto& link, const auto&) {
        EXPECT_EQ(link.url, source.url);
        return LibraryUrlResponse{xml, {}};
    }, stop);
    ASSERT_EQ(result.updated, 1u) << result.firstError;
    EXPECT_EQ(readLibraryFile(root / source.filename, source.limit), local);
    EXPECT_EQ(readLibraryFile(copy, source.limit), xml);
}
