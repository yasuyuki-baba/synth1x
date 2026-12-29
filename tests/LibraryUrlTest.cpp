#include "host/LibraryUrl.h"
#include "../Synth1X/editor/LibraryDownload.h"
#include "host/LibraryFiles.h"
#include "host/PatchCatalog.h"
#include "support/BankFiles.h"
#include <gtest/gtest.h>

using namespace synth1x::host;
namespace fs = std::filesystem;
namespace
{
const std::string patch = "Owned lead\nver=113\n19,93\n";
}

TEST(LibraryUrl, EnforcesTheByteLimitDuringStreamingAndStopsOnCancel)
{
    using synth1x::editor::native::LibraryDownload;
    LibraryDownload batch("https://example.org/Pads.zip", 5);
    EXPECT_TRUE(batch.append("123", 3));
    EXPECT_TRUE(batch.append("45", 2));
    EXPECT_FALSE(batch.append("6", 1));
    EXPECT_EQ(batch.bytes, "12345");
    EXPECT_FALSE(batch.error.empty());

    LibraryDownload cancelled("https://example.org/Lead.sy1", 32);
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
        "https://example.org/..%2fbank.zip", "https://example.org/a%5Cbank.zip",
        "https://example.org/.hidden.zip", "https://example.org/C%3Afile.sy1",
        "https://example.org/CON.zip", "https://example.org/lPt1.bank.zip",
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
