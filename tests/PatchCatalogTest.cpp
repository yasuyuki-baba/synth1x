#include <gtest/gtest.h>
#include "host/PatchCatalog.h"
#include "host/ProcessorBridge.h"
#include "host/PatchTagInference.h"
#include "editor/EditorLibraryInteraction.h"
#include "editor/EditorPresetFile.h"
#include "patch/PatchFormat.h"
#include <miniz.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <algorithm>

using namespace synth1x::host;
namespace {
namespace fs=std::filesystem;

std::vector<std::string> inferPatchTags(std::string_view name, const std::array<float,129>& dials)
{
    std::vector<std::string> tags;
    for (auto& suggestion : explainPatchTags(name, dials))
        tags.push_back(std::move(suggestion.tag));
    return tags;
}

struct CatalogFiles {
    fs::path dir;
    CatalogFiles() {
        static std::atomic<unsigned> serial{0};
        dir=fs::temp_directory_path()/("synth1x-catalog-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(serial++));
        fs::create_directories(dir);
    }
    ~CatalogFiles(){std::error_code ignored;fs::remove_all(dir,ignored);}
    fs::path bank(const std::string& name,const std::vector<std::pair<std::string,std::string>>& patches) {
        const auto path=dir/name;mz_zip_archive zip{};
        if(!mz_zip_writer_init_file(&zip,path.string().c_str(),0))throw std::runtime_error("ZIP creation failed");
        for(const auto& [file,text]:patches)
            if(!mz_zip_writer_add_mem(&zip,file.c_str(),text.data(),text.size(),MZ_BEST_COMPRESSION))throw std::runtime_error("ZIP write failed");
        if(!mz_zip_writer_finalize_archive(&zip))throw std::runtime_error("ZIP finalize failed");
        mz_zip_writer_end(&zip);return path;
    }
};
// Exercise the same registration API and conflict policy as the editor.
bool registerSource(PatchCatalog& catalog, const std::string& path,
                    PresetImportResult& result, std::string& error)
{
    const bool ok = catalog.registerFiles(path, [](const auto&) { return ConflictChoice{}; }, result);
    error = result.errors.empty() ? "" : result.errors.front();
    return ok;
}
const std::string warm="Warm Pad\nver=113\n19,97\n29,87\n";
const std::string bass="Soft Bass\nver=113\n19,83\n29,76\n";
const std::string lead="Bright Lead\nver=113\n19,103\n29,85\n";
std::size_t imported(const PatchCatalog& catalog) {
    if(!catalog.patches().empty())return 0;
    throw std::runtime_error("Missing imported patch");
}
}

TEST(PatchCatalog, ImportAccumulatesAndSurvivesSourceRemovalAndNewInstance) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(catalog.reload(error))<<error;const auto initial=catalog.patches().size();ASSERT_EQ(initial,0u);
    const auto first=files.bank("Ambient.zip",{{"1.sy1",warm},{"2.sy1",bass}});
    const auto second=files.bank("Leads.zip",{{"1.sy1",lead},{"duplicate.sy1",warm}});
    ASSERT_TRUE(registerSource(catalog,first.string(),result,error))<<error;EXPECT_EQ(result.ids.size(),2u);
    ASSERT_TRUE(registerSource(catalog,second.string(),result,error))<<error;EXPECT_EQ(result.ids.size(),2u);EXPECT_EQ(result.skipped,0u);
    EXPECT_EQ(catalog.patches().size(),initial+4);
    fs::remove(first);fs::remove(second);
    PatchCatalog reopened(files.dir/"Library");ASSERT_TRUE(reopened.reload(error))<<error;
    EXPECT_EQ(reopened.patches().size(),initial+4);
    const auto matches=reopened.search({"WARM pad ambient"});ASSERT_EQ(matches.size(),1u);
    EXPECT_EQ(reopened.patches()[matches[0]].patch.text,warm);
    ASSERT_TRUE(registerSource(reopened,files.bank("Again.zip",{{"same.sy1",warm}}).string(),result,error));
    EXPECT_EQ(result.ids.size(),1u);EXPECT_EQ(result.skipped,0u);
}
TEST(PatchCatalog, InvalidOpaqueHeaderCannotReplaceAPresetOrBlockOtherSounds)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", incoming = files.dir / "Pad.sy1";
    const std::string bad = "Bad\nver=113\n=Code\n19,12\n";
    fs::create_directories(root);
    std::ofstream(root / "Pad.sy1", std::ios::binary) << warm;
    std::ofstream(incoming, std::ios::binary) << bad;
    PatchCatalog catalog(root);
    PresetImportResult result;
    EXPECT_FALSE(catalog.registerFiles(libraryPathUtf8(incoming), [](const auto&) {
        return ConflictChoice{FileConflict::replace};
    }, result));
    EXPECT_TRUE(result.catalogReady);
    EXPECT_EQ(result.imported, 0u);
    EXPECT_FALSE(result.errors.empty());
    EXPECT_EQ(readLibraryFile(root / "Pad.sy1", warm.size()), warm);

    // A bad source already on disk remains visible with its own error.
    files.bank("Library/Bank.zip", {{"1.sy1", bad}, {"2.sy1", bass}});
    std::string error;
    for (int pass = 0; pass < 2; ++pass)
    {
        ASSERT_TRUE(catalog.reload(error)) << error;
        ASSERT_EQ(catalog.patches().size(), 3u);
        for (const auto& entry : catalog.patches())
            EXPECT_EQ(!entry.error.empty(), entry.patch.text == bad) << entry.location;
    }
    EXPECT_EQ(catalog.tagCacheStats().reused, 3u);
}
TEST(PatchCatalog, TagsAndFavoritesAreSeparatePersistentMetadataAndCombineWithSearch) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    const auto source=files.bank("Ambient.zip",{{"1.sy1",warm},{"2.sy1",bass}});
    ASSERT_TRUE(registerSource(catalog,source.string(),result,error))<<error;
    const auto patch=catalog.patches()[imported(catalog)];
    ASSERT_TRUE(catalog.setTags(patch.id," Pad , warm, 柔らかい, PAD, ",error))<<error;
    ASSERT_TRUE(catalog.setFavorite(patch.id,true,error));
    PatchCatalog reopened(files.dir/"Library");ASSERT_TRUE(reopened.reload(error))<<error;
    CatalogFilter filter{"AMBIENT 柔らかい",patch.bankId,"pAd",true};
    const auto matches=reopened.search(filter);ASSERT_EQ(matches.size(),1u);
    const auto& recalled=reopened.patches()[matches[0]];
    EXPECT_EQ(recalled.patch.text,warm);EXPECT_EQ(recalled.tags,(std::vector<std::string>{"Pad","warm","柔らかい"}));
    filter.query="Bass";EXPECT_TRUE(reopened.search(filter).empty());
    filter.query.clear();filter.bankId="factory";EXPECT_TRUE(reopened.search(filter).empty());
    ASSERT_TRUE(reopened.setTags(patch.id,"",error));ASSERT_TRUE(reopened.setFavorite(patch.id,false,error));
    ASSERT_TRUE(catalog.reload(error));EXPECT_TRUE(catalog.search({"柔らかい"}).empty());
    EXPECT_TRUE(catalog.search({"", "", "", true}).empty());
    PatchLibrary original;ASSERT_TRUE(original.openFile(source.string(),error));EXPECT_EQ(original.patches()[0].text,warm);
}
TEST(PatchCatalog, EveryImportedBankCanBeTaggedFavoritedAndRefreshedAfterFileDeletion) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(catalog.reload(error));EXPECT_TRUE(catalog.patches().empty());
    ASSERT_TRUE(registerSource(catalog,files.bank("Factory.zip",{{"1.sy1",warm},{"2.sy1",bass}}).string(),result,error));
    const auto id=catalog.patches()[0].id,bank=catalog.patches()[0].bankId;
    ASSERT_TRUE(catalog.setTags(id,"My choice",error));ASSERT_TRUE(catalog.setFavorite(id,true,error));
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.search({"",bank,"my choice",true}).size(),1u);
    ASSERT_TRUE(fs::remove(catalog.root()/bank));
    ASSERT_TRUE(catalog.reload(error));EXPECT_TRUE(catalog.patches().empty());
}

TEST(PatchCatalog, ProgramNumbersReferToFavoritesIndependentOfFileNames)
{
    CatalogFiles files;
    PatchCatalog catalog(files.dir/"Library"), other(catalog.root());
    std::string error;
    PresetImportResult result;
    const auto source = files.bank("Own.zip", {{"Warm strings.sy1",warm},{"bass.sy1",bass}});
    ASSERT_TRUE(registerSource(catalog, source.string(), result, error)) << error;
    ASSERT_TRUE(other.reload(error)) << error;
    const auto matches = catalog.search({"Warm Pad"});
    ASSERT_EQ(matches.size(), 1u);
    const auto patch = catalog.patches()[matches.front()];

    EXPECT_FALSE(catalog.assignProgram(0, patch.id, error));
    ASSERT_TRUE(catalog.setFavorite(patch.id, true, error)) << error;
    EXPECT_FALSE(catalog.assignProgram(-1, patch.id, error));
    EXPECT_FALSE(catalog.assignProgram(128, patch.id, error));
    ASSERT_TRUE(catalog.assignProgram(0, patch.id, error)) << error;
    ASSERT_TRUE(other.assignProgram(127, patch.id, error)) << error;
    EXPECT_FALSE(other.assignProgram(0, patch.id, error));
    ASSERT_TRUE(catalog.setFavorite(patch.id, false, error)) << error;

    std::array<std::string, PatchCatalog::programCount> assignments;
    ASSERT_TRUE(other.readProgramAssignments(assignments, error)) << error;
    EXPECT_EQ(assignments[0], patch.id);
    EXPECT_EQ(assignments[127], patch.id);
    EXPECT_TRUE(assignments[1].empty());
    const auto* recalled = other.findPatch(other.readProgramAssignment(127, error));
    ASSERT_TRUE(recalled) << error;
    EXPECT_EQ(recalled->patch.text, warm);
    EXPECT_TRUE(other.readProgramAssignment(1, error).empty());
    EXPECT_TRUE(error.empty());
    EXPECT_FALSE(other.clearProgram(127, "different sound", error));

    ASSERT_TRUE(fs::remove(patch.file));
    ASSERT_TRUE(other.reload(error)) << error;
    EXPECT_EQ(other.readProgramAssignment(127, error), patch.id);
    EXPECT_FALSE(other.findPatch(patch.id));
    ASSERT_TRUE(other.clearProgram(127, patch.id, error)) << error;
    ASSERT_TRUE(catalog.readProgramAssignments(assignments, error)) << error;
    EXPECT_TRUE(assignments[127].empty());
    EXPECT_EQ(assignments[0], patch.id);
}

TEST(PatchCatalog, EmptyLibraryKeepsInitAndExistingSoundStateIndependent) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");ProcessorBridge sounding;std::string error;
    const auto init=sounding.saveState();ASSERT_TRUE(catalog.reload(error));EXPECT_TRUE(catalog.patches().empty());
    EXPECT_EQ(sounding.currentPatchName(),"Init");EXPECT_EQ(sounding.saveState(),init);
    ASSERT_TRUE(sounding.loadPatch(warm,error));const auto edited=sounding.saveState();
    ASSERT_TRUE(catalog.reload(error));EXPECT_TRUE(catalog.patches().empty());EXPECT_EQ(sounding.saveState(),edited);
}
TEST(PatchCatalog, KeywordSearchRetainsNaturalOrderAndFindsCommaTitles) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    const auto source=files.bank("Owned.zip",{
        {"bank/10.SY1","Owned lead (wheel,aftertouch)\nver=113\n19,100\n"},
        {"bank/2.sy1",bass}});
    ASSERT_TRUE(registerSource(catalog,source.string(),result,error))<<error;
    EXPECT_EQ(catalog.search({"  WHEEL,AFTERTOUCH  "}),(std::vector<std::size_t>{1}));
    EXPECT_EQ(catalog.search({"bank/2"}),(std::vector<std::size_t>{0}));
    EXPECT_EQ(catalog.search({""}),(std::vector<std::size_t>{0,1}));
    EXPECT_TRUE(catalog.search({"no such patch"}).empty());
    EXPECT_TRUE(catalog.patches()[1].patch.name.ends_with("(wheel,aftertouch)"));
}
TEST(PatchCatalog, InvalidRowsRemainVisibleAlongsideValidRowsWithoutChangingSound) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");ProcessorBridge sounding;std::string error;PresetImportResult result;
    ASSERT_TRUE(sounding.loadPatch(lead,error));const auto state=sounding.saveState();
    ASSERT_TRUE(registerSource(catalog,files.bank("Good.zip",{{"1.sy1",warm}}).string(),result,error));
    const auto count=catalog.patches().size();
    EXPECT_FALSE(registerSource(catalog,files.bank("Bad.zip",{{"1.sy1",bass},{"2.sy1","Invalid\nver=999\n19,0\n"}}).string(),result,error));
    EXPECT_EQ(result.ids.size(),2u);EXPECT_EQ(catalog.patches().size(),count+2);
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.patches().size(),count+2);
    EXPECT_EQ(std::count_if(catalog.patches().begin(),catalog.patches().end(),[](const auto& p){return !p.error.empty();}),1);
    EXPECT_EQ(sounding.saveState(),state);
    EXPECT_FALSE(catalog.setTags("../../outside","escape",error));
}
TEST(PatchCatalog, DeletingTheRegisteredArchivePreservesSourceAndSelfContainedRecall) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    const auto source=files.bank("Owned.zip",{{"1.sy1",warm},{"2.sy1",bass}});
    ASSERT_TRUE(registerSource(catalog,source.string(),result,error));const auto p=catalog.patches()[imported(catalog)];
    ProcessorBridge sounding,recalled;ASSERT_TRUE(sounding.loadProgram(p.patch.text,p.program,error,p.patch.name));
    const auto state=sounding.saveState();ASSERT_TRUE(catalog.setTags(p.id,"Pad",error));
    ASSERT_TRUE(catalog.reload(error));
    EXPECT_EQ(catalog.search({"Warm",p.bankId}).size(),1u);ASSERT_EQ(catalog.search({"",p.bankId}).size(),2u);
    ASSERT_TRUE(fs::remove(p.file));ASSERT_TRUE(catalog.reload(error));
    EXPECT_TRUE(catalog.search({"",p.bankId}).empty());EXPECT_TRUE(fs::exists(source));
    recalled.restoreState(state.data(),static_cast<int>(state.size()));EXPECT_EQ(recalled.currentPatchName(),p.patch.name);EXPECT_EQ(recalled.saveState(),state);
}
TEST(PatchCatalog, SeparateInstancesRefreshBeforeImportAndMetadataPersists) {
    CatalogFiles files;PatchCatalog first(files.dir/"Library"),second(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(first.reload(error));ASSERT_TRUE(second.reload(error));
    const auto source=files.bank("Owned.zip",{{"1.sy1",warm}});
    ASSERT_TRUE(registerSource(first,source.string(),result,error));
    PresetImportResult skipped;ASSERT_TRUE(second.registerFiles(source.string(),[](const auto&){return ConflictChoice{FileConflict::skip};},skipped));EXPECT_EQ(skipped.imported,0u);EXPECT_EQ(skipped.skipped,1u);
    const auto p=second.patches()[imported(second)];
    ASSERT_TRUE(second.setTags(p.id,"Pad",error));ASSERT_TRUE(first.reload(error));
    ASSERT_TRUE(first.setFavorite(p.id,true,error));ASSERT_TRUE(second.reload(error));
    EXPECT_EQ(second.search({"",p.bankId,"pad",true}).size(),1u);
}
TEST(PatchCatalog, RejectsOversizedTagWithoutChangingMetadata) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(registerSource(catalog,files.bank("Owned.zip",{{"1.sy1",warm}}).string(),result,error));
    const auto id=catalog.patches()[0].id;
    ASSERT_TRUE(catalog.setTags(id,"Pad",error));
    EXPECT_FALSE(catalog.setTags(id,std::string(129,'a'),error));ASSERT_TRUE(catalog.reload(error));
    EXPECT_EQ(catalog.patches()[0].tags,(std::vector<std::string>{"Pad"}));
}

TEST(PatchCatalog, FolderImportPreservesRelativeNamesAndNaturalOrder) {
    CatalogFiles files;const auto folder=files.dir/"OwnedFolder";
    fs::create_directories(folder/"Nested");
    {std::ofstream out(folder/"Nested"/"10.sy1",std::ios::binary);out<<bass;}
    {std::ofstream out(folder/"Nested"/"2.sy1",std::ios::binary);out<<warm;}
    PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(registerSource(catalog,folder.string()+"/",result,error))<<error;EXPECT_EQ(result.ids.size(),2u);
    const auto i=imported(catalog);EXPECT_EQ(catalog.patches()[i].patch.text,warm);
    EXPECT_EQ(catalog.patches()[i].bankName,"OwnedFolder/Nested");
    EXPECT_EQ(catalog.search({"OwnedFolder/Nested/2.sy1"}),(std::vector<std::size_t>{i}));
    const auto bankId=catalog.patches()[i].bankId;
    EXPECT_EQ(catalog.search({"",bankId}).size(),2u);
    fs::remove_all(folder);ASSERT_TRUE(catalog.reload(error));
    EXPECT_EQ(catalog.patches()[i].bankName,"OwnedFolder/Nested");
    EXPECT_EQ(catalog.patches()[i].bankId,bankId);
    EXPECT_EQ(catalog.search({"OwnedFolder"}).size(),2u);
}

TEST(PatchCatalog, ThousandsOfSoundsRetainBankOrdinalsAndCanBeNarrowed) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    for(const auto* bank:{"bulk-a","bulk-b"}) {
        std::vector<std::pair<std::string,std::string>> patches;
        for(int i=0;i<2100;++i)patches.push_back({std::to_string(i)+".sy1",std::string(bank)+" "+std::to_string(i)+"\nver=113\n19,91\n"});
        ASSERT_TRUE(registerSource(catalog,files.bank(std::string(bank)+".zip",patches).string(),result,error))<<error;
        EXPECT_EQ(result.ids.size(),2100u);
    }
    const auto matches=catalog.search({"bulk-b 2099"});ASSERT_EQ(matches.size(),1u);EXPECT_GT(matches[0],4095u);
    const auto p=catalog.patches()[matches[0]];EXPECT_EQ(p.program,2099);
    ASSERT_TRUE(catalog.setTags(p.id,"Pad, Warm",error));ASSERT_TRUE(catalog.setFavorite(p.id,true,error));
    EXPECT_EQ(catalog.search({"warm",p.bankId,"pad",true}),matches);
    ProcessorBridge processor;ASSERT_TRUE(processor.loadProgram(p.patch.text,p.program,error,p.patch.name));
    EXPECT_EQ(processor.currentProgram(),2099);
}

TEST(PatchCatalog, LegacyManagedBanksAndMetadataRemainReadableAlongsideFiles) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root/"banks/bank-legacy");
    std::ofstream(root/"banks/bank-legacy/name")<<"Existing bank";
    std::ofstream(root/"banks/bank-legacy/0002.sy1")<<warm;
    std::ofstream(root/"banks/bank-legacy/0002.name")<<"Existing name";
    fs::create_directories(root/"tags");std::ofstream(root/"tags/bank-legacy_0002.tags")<<"Pad";
    fs::create_directories(root/"favorites");std::ofstream(root/"favorites/bank-legacy_0002.fav")<<"favorite";
    std::ofstream(root/"New.sy1")<<bass;PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;
    ASSERT_EQ(catalog.patches().size(),2u);auto matches=catalog.search({"existing","bank-legacy","Pad",true});ASSERT_EQ(matches.size(),1u);
    EXPECT_EQ(catalog.patches()[matches[0]].id,"bank-legacy/0002");EXPECT_EQ(catalog.patches()[matches[0]].program,2);
}

TEST(PatchCatalog, FiveDigitLegacyManagedOrdinalsKeepTheirIdentity) {
    CatalogFiles files;const auto root=files.dir/"Library",bank=root/"banks/bank-legacy";
    fs::create_directories(bank);std::ofstream(bank/"name")<<"Existing bank";
    std::ofstream(bank/"10000.sy1")<<warm;std::ofstream(bank/"10000.name")<<"Existing high ordinal";
    ASSERT_TRUE(PresetFiles::isManagedPatch(root,bank/"10000.sy1"));
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;
    ASSERT_EQ(catalog.patches().size(),1u);EXPECT_EQ(catalog.patches()[0].id,"bank-legacy/10000");
    EXPECT_EQ(catalog.patches()[0].program,10000);
    ASSERT_TRUE(catalog.setFavorite(catalog.patches()[0].id,true,error))<<error;
    ASSERT_TRUE(catalog.reload(error))<<error;EXPECT_TRUE(catalog.patches()[0].favorite);
}

TEST(PatchCatalog, RegistrationFilterTracksExactFilesAndRetainsZipAsOneFile) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");std::string error;
    const auto zip=files.bank("Owned.zip",{{"1.sy1",warm},{"2.sy1",bass}});
    PresetImportResult result;ASSERT_TRUE(catalog.registerFiles(zip.string(),[](const auto&){return ConflictChoice{};},result));
    EXPECT_TRUE(fs::is_regular_file(catalog.root()/"Owned.zip"));EXPECT_FALSE(fs::exists(catalog.root()/"banks"));ASSERT_EQ(result.ids.size(),2u);
    CatalogFilter filter;filter.registeredOnly=true;filter.registeredIds={result.ids[0]};EXPECT_EQ(catalog.search(filter).size(),1u);
    const auto previous=catalog.patches()[0].patch.text;PresetImportResult skipped;
    ASSERT_TRUE(catalog.registerFiles(zip.string(),[](const auto&){return ConflictChoice{FileConflict::skip,true};},skipped));EXPECT_TRUE(skipped.ids.empty());EXPECT_EQ(skipped.skipped,1u);EXPECT_EQ(catalog.patches()[0].patch.text,previous);
}

TEST(PatchCatalog, FailedRegistrationReloadKeepsThePreviousCatalogSnapshot) {
    CatalogFiles files;const auto root=files.dir/"Library";PatchCatalog catalog(root);std::string error;
    const auto source=files.bank("Owned.zip",{{"1.sy1",warm}});PresetImportResult result;
    ASSERT_TRUE(catalog.registerFiles(source.string(),[](const auto&){return ConflictChoice{};},result));ASSERT_TRUE(result.catalogReady);
    const auto original=catalog.patches()[0].id;fs::rename(root,files.dir/"Backup");std::ofstream(root)<<"not a directory";
    EXPECT_FALSE(catalog.registerFiles(source.string(),[](const auto&){return ConflictChoice{};},result));EXPECT_FALSE(result.catalogReady);
    ASSERT_EQ(catalog.patches().size(),1u);EXPECT_EQ(catalog.patches()[0].id,original);
}

TEST(PatchCatalog, WritesRefreshTheCatalogWithCachedArchivesAndKeepImportErrors) {
    CatalogFiles files;
    PatchCatalog catalog(files.dir/"Library");
    const auto original = files.bank("Original.zip", {{"1.sy1", warm}});
    const auto mixed = files.bank("Mixed.zip", {{"2.sy1", bass}, {"3.sy1", "Bad\nver=999\n0,0\n"}});
    const auto keep = [](const auto&) { return ConflictChoice{}; };
    PresetImportResult result;
    ASSERT_TRUE(catalog.registerFiles(original.string(), keep, result));

    EXPECT_FALSE(catalog.registerFiles(mixed.string(), keep, result));
    EXPECT_TRUE(result.catalogReady);
    EXPECT_EQ(result.imported, 1u);
    EXPECT_EQ(catalog.tagCacheStats().reusedArchives, 1u);
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_TRUE(result.errors.front().starts_with("Mixed.zip / 3.sy1: "));
    ASSERT_EQ(result.ids.size(), 2u);
    CatalogFilter filter;
    filter.registeredOnly = true;
    filter.registeredIds = result.ids;
    const auto matches = catalog.search(filter);
    ASSERT_EQ(matches.size(), 2u);
    for (const auto index : matches)
        EXPECT_EQ(catalog.patches()[index].file.filename(), "Mixed.zip");

    std::string id, error;
    ASSERT_TRUE(catalog.saveFile("Saved.sy1", warm, false, id, error)) << error;
    EXPECT_EQ(catalog.tagCacheStats().reusedArchives, 2u);
    ASSERT_EQ(catalog.patches().size(), 4u);
    EXPECT_TRUE(std::any_of(catalog.patches().begin(), catalog.patches().end(),
                            [&](const auto& entry) { return entry.id == id && entry.error.empty(); }));
}

TEST(PatchCatalog, RefreshDiscoversDroppedZipsInsideOrdinaryAndFormerStorageFolders) {
    CatalogFiles files;const auto root=files.dir/"Library";PatchCatalog catalog(root);std::string error;
    ASSERT_TRUE(catalog.reload(error));ProcessorBridge sounding;const auto before=sounding.saveState();
    const auto source=files.bank("External.zip",{{"Nested/1.sy1",warm}});
    for(const auto* folder:{"", "banks", "tags", "favorites", "banks/bank-user"}) {
        const auto destination=root/folder/"Dropped.ZIP";fs::create_directories(destination.parent_path());fs::copy_file(source,destination);
    }
    ASSERT_TRUE(catalog.reload(error))<<error;
    EXPECT_EQ(catalog.patches().size(),5u);
    EXPECT_EQ(catalog.search({"Dropped nested warm"}).size(),5u);
    EXPECT_EQ(sounding.saveState(),before);
}

TEST(PatchCatalog, RefreshKeepsManagedIdsWithoutHidingNewSourcesInTheSameFolder) {
    CatalogFiles files;const auto root=files.dir/"Library";const auto bank=root/"banks/bank-existing";
    fs::create_directories(bank);std::ofstream(bank/"name")<<"Existing bank";
    std::ofstream(bank/"0002.sy1")<<warm;std::ofstream(bank/"0002.name")<<"Existing sound";
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error));ASSERT_EQ(catalog.patches().size(),1u);
    const auto original=catalog.patches()[0].id;ASSERT_TRUE(catalog.setFavorite(original,true,error));
    const auto source=files.bank("External.zip",{{"1.sy1",lead}});fs::copy_file(source,bank/"Added.zip");
    std::ofstream(bank/"Bass.sy1")<<bass;
    // A numbered loose file without a legacy display label is still an ordinary preset.
    std::ofstream(bank/"0003.SY1")<<bass;
    ASSERT_TRUE(catalog.reload(error))<<error;EXPECT_EQ(catalog.patches().size(),4u);
    EXPECT_EQ(std::count_if(catalog.patches().begin(),catalog.patches().end(),[&](const auto& p){return p.id==original && p.favorite;}),1);
    EXPECT_EQ(catalog.search({"Added lead"}).size(),1u);
}

TEST(PatchCatalog, UnrelatedFileNamedBanksDoesNotBlockDroppedZipDiscovery) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root);std::ofstream(root/"banks")<<"ordinary file";
    const auto source=files.bank("External.zip",{{"1.sy1",warm}});fs::copy_file(source,root/"Added.zip");
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;ASSERT_EQ(catalog.patches().size(),1u);
    EXPECT_EQ(catalog.patches()[0].patch.text,warm);
}

TEST(PatchCatalog, FiveDigitProgramOrdinalsImportAndReloadWithoutTruncation) {
    CatalogFiles files;std::vector<std::pair<std::string,std::string>> patches;
    for(int i=0;i<=10000;++i)
        patches.emplace_back(std::to_string(i)+".sy1","Owned sound "+std::to_string(i)+"\nver=113\n19,97\n29,87\n");
    patches.back().second+="2,135\n";
    const auto bank=files.bank("Large.zip",patches);
    PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(registerSource(catalog,bank.string(),result,error))<<error;
    EXPECT_EQ(result.ids.size(),10001u);EXPECT_EQ(result.skipped,0u);
    fs::remove(bank);PatchCatalog reopened(files.dir/"Library");
    ASSERT_TRUE(reopened.reload(error))<<error;ASSERT_EQ(reopened.patches().size(),10001u);
    const auto matches=reopened.search({"Owned sound 10000"});ASSERT_EQ(matches.size(),1u);
    const auto& last=reopened.patches()[matches[0]];EXPECT_EQ(last.program,10000);
    ProcessorBridge selected;ASSERT_TRUE(selected.loadProgram(last.patch.text,last.program,error,last.patch.name))<<error;
    EXPECT_EQ(selected.currentProgram(),10000);
}


TEST(PatchCatalog, ZipDirectoryBanksIncludeAncestorsAndPreserveSoundIdentity) {
    CatalogFiles files;const auto source=files.bank("Collection.zip",{
        {"root.sy1",warm},{"Pads/1.sy1",warm},{"Pads/Deep/2.sy1",bass},
        {"PadsExtra/3.sy1",lead},{"Other/Deep/4.sy1",lead}});
    const auto root=files.dir/"Library";
    PatchCatalog catalog(root);std::string error;PresetImportResult result;
    ASSERT_TRUE(registerSource(catalog,source.string(),result,error))<<error;
    EXPECT_EQ(result.ids.size(),5u);
    const auto banks=catalog.banks();std::vector<std::string> ids;
    for(const auto& bank:banks)ids.push_back(bank.id);
    EXPECT_EQ(ids,(std::vector<std::string>{"Collection.zip","Collection.zip/Other",
        "Collection.zip/Other/Deep","Collection.zip/Pads","Collection.zip/Pads/Deep","Collection.zip/PadsExtra"}));
    EXPECT_EQ(catalog.search({"","Collection.zip"}).size(),1u);
    EXPECT_EQ(catalog.search({"","Collection.zip/Pads"}).size(),1u);
    const auto deep=catalog.search({"","Collection.zip/Pads/Deep"});ASSERT_EQ(deep.size(),1u);
    const auto patch=catalog.patches()[deep.front()];
    EXPECT_EQ(patch.bankName,"Collection.zip/Pads/Deep");
    EXPECT_EQ(patch.archiveEntry,"Pads/Deep/2.sy1");
    PresetFiles original(root);ASSERT_TRUE(original.scan(error));
    const auto originalEntry=std::find_if(original.entries().begin(),original.entries().end(),
        [&](const auto& p){return p.archiveEntry==patch.archiveEntry;});
    ASSERT_NE(originalEntry,original.entries().end());
    EXPECT_EQ(patch.id,originalEntry->id);EXPECT_EQ(patch.program,originalEntry->program);
    EXPECT_EQ(patch.patch.text,bass);
    ASSERT_TRUE(catalog.setFavorite(patch.id,true,error));ASSERT_TRUE(catalog.setTags(patch.id,"soft",error));
    PatchCatalog reopened(root);ASSERT_TRUE(reopened.reload(error));
    const auto matches=reopened.search({"Bass","Collection.zip/Pads/Deep","soft",true});ASSERT_EQ(matches.size(),1u);
    const auto& recalled=reopened.patches()[matches[0]];
    EXPECT_EQ(recalled.id,patch.id);EXPECT_EQ(recalled.program,patch.program);EXPECT_EQ(recalled.patch.text,bass);
    // Selecting a logical sub-bank leaves its containing archive and siblings intact.
    EXPECT_TRUE(fs::exists(root/"Collection.zip"));EXPECT_EQ(reopened.patches().size(),5u);
    ASSERT_TRUE(fs::remove(root/"Collection.zip"));
    ASSERT_TRUE(reopened.reload(error));EXPECT_TRUE(reopened.patches().empty());
}

TEST(PatchCatalog, OrdinaryDirectoriesAndNestedZipsShareBankHierarchy) {
    CatalogFiles files;const auto root=files.dir/"Library";
    for(const auto* folder:{"Set/Pads/Deep","Set/PadsExtra","Other/Pads"})fs::create_directories(root/folder);
    std::ofstream(root/"root.sy1")<<lead;
    std::ofstream(root/"Set/Pads/1.sy1")<<warm;
    std::ofstream(root/"Set/Pads/Deep/2.sy1")<<bass;
    std::ofstream(root/"Set/PadsExtra/3.sy1")<<lead;
    std::ofstream(root/"Other/Pads/4.sy1")<<bass;
    const auto zip=files.bank("Nested.zip",{{"Inside/5.sy1",warm}});
    fs::copy_file(zip,root/"Set/Pads/Nested.zip");
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;
    EXPECT_EQ(catalog.search({"","Set"}).size(),0u);
    EXPECT_EQ(catalog.search({"","Set/Pads"}).size(),1u);
    EXPECT_EQ(catalog.search({"","Set/Pads/Deep"}).size(),1u);
    EXPECT_EQ(catalog.search({"","Other/Pads"}).size(),1u);
    EXPECT_EQ(catalog.search({"","Set/Pads/Nested.zip"}).size(),0u);
    EXPECT_EQ(catalog.search({"","Set/Pads/Nested.zip/Inside"}).size(),1u);
    EXPECT_EQ(catalog.search({"","."}).size(),1u);
    const auto banks=catalog.banks();
    for(const auto* id:{".","Set","Set/Pads","Set/Pads/Deep","Set/PadsExtra","Other","Other/Pads", "Set/Pads/Nested.zip", "Set/Pads/Nested.zip/Inside"})
        EXPECT_NE(std::find_if(banks.begin(),banks.end(),[&](const auto& bank){return bank.id==id;}),banks.end())<<id;
    EXPECT_EQ(catalog.search({"Set/Pads/1.sy1"}).size(),1u);
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.patches().size(),6u);
    EXPECT_EQ(catalog.search({"Bright Lead","Set"}).size(),0u);
}

TEST(PatchCatalog, ZipDirectoryBanksKeepUtf8AndOriginalBackslashEntryNames) {
    CatalogFiles files;const auto source=files.bank("Sounds.zip",{{"音色\\Pad\\1.sy1",warm},{"音色/Pad/2.sy1",bass}});
    PatchCatalog catalog(files.dir/"Library");std::string error;PresetImportResult result;
    ASSERT_TRUE(registerSource(catalog,source.string(),result,error))<<error;
    const auto matches=catalog.search({"","Sounds.zip/音色/Pad"});ASSERT_EQ(matches.size(),2u);
    EXPECT_EQ(catalog.search({"","Sounds.zip/音色"}).size(),0u);
    EXPECT_EQ(catalog.patches()[matches[0]].archiveEntry,"音色/Pad/2.sy1");
    EXPECT_EQ(catalog.patches()[matches[1]].archiveEntry,"音色\\Pad\\1.sy1");
}

TEST(PatchTagInference, UsesWordBoundariesAndDistinctModesWithShortFeatureNames) {
    std::array<float,129> p{};p[27]=107;p[25]=0;p[28]=0;
    auto has=[](const auto& tags,const auto& tag){return std::find(tags.begin(),tags.end(),tag)!=tags.end();};
    EXPECT_FALSE(has(inferPatchTags("Bassoon compass",p),"Bass"));
    EXPECT_TRUE(has(inferPatchTags("BS Warm",p),"Bass"));
    EXPECT_FALSE(has(inferPatchTags("Warm BS",p),"Bass"));
    EXPECT_TRUE(has(inferPatchTags("WarmPad",p),"Pad"));
    p[38]=1;p[45]=100;p[73]=1;p[93]=4;p[77]=1;p[78]=0;
    auto tags=inferPatchTags("Owned",p);
    EXPECT_TRUE(has(tags,"Mono"));EXPECT_FALSE(has(tags,"Legato"));
    EXPECT_TRUE(has(tags,"FM"));EXPECT_TRUE(has(tags,"Unison"));EXPECT_TRUE(has(tags,"Distortion"));
    p[38]=2;p[7]=1;tags=inferPatchTags("Owned",p);
    EXPECT_TRUE(has(tags,"Legato"));EXPECT_FALSE(has(tags,"Mono"));EXPECT_FALSE(has(tags,"FM"));
    p[59]=0;EXPECT_FALSE(has(inferPatchTags("ARP Owned",p),"Arp"));
    p[59]=1;EXPECT_TRUE(has(inferPatchTags("ARP Owned",p),"Arp"));
    p[25]=110;EXPECT_TRUE(has(inferPatchTags("Pluck",p),"Pluck"));
    EXPECT_TRUE(has(inferPatchTags("Owned",p),"Slow attack"));
}

TEST(PatchTagInference, RecognizesLeadingCategoriesAndAcronymBoundariesWithoutSubstringMatches) {
    std::array<float,129> p{};p[27]=107;
    const std::pair<const char*,const char*> names[] {
        {"KEY Amber","Keys"},{"key:Amber","Keys"},{"LED Copper","Lead"},
        {"ORG Current","Organ"},{"DRM Quartz","Percussion"},{"BA Round","Bass"},
        {"PNO Glass","Keys"},{"01 [LD] Copper","Lead"},
        {"LDSoft","Lead"},{"BSDeep","Bass"},{"STRWarm","Strings"},
        {"PADWarm","Pad"},{"FXSweep","FX"},{"EPiano","Keys"},{"PADs","Pad"},{"STRings","Strings"}
    };
    for(const auto& [name,tag]:names) {
        SCOPED_TRACE(name);const auto tags=inferPatchTags(name,p);
        EXPECT_EQ(std::count(tags.begin(),tags.end(),tag),1);
    }
    for(const auto* name:{"STRANGE","BASALT","Blossom","compass","Warm KEY","Warm LED","Warm ORG"}) {
        SCOPED_TRACE(name);EXPECT_EQ(inferPatchTags(name,p),inferPatchTags("Owned",p));
    }
}

TEST(PatchTagInference, PlayingModeFollowsSettingsDespiteConflictingNames) {
    std::array<float,129> p{};
    constexpr std::array modes{"Poly","Mono","Legato"};
    for(int mode=0;mode<3;++mode) {
        p[38]=static_cast<float>(mode);
        for(const auto* name:{"Owned","POLY Amber","Mono Amber","Legato Amber","PolySynth"}) {
            SCOPED_TRACE(name);
            SCOPED_TRACE(mode);const auto tags=inferPatchTags(name,p);
            for(int candidate=0;candidate<3;++candidate)
                EXPECT_EQ(std::count(tags.begin(),tags.end(),modes[candidate]),candidate==mode ? 1 : 0);
        }
    }
}

TEST(PatchTagInference, NamedCategoriesHaveReasonsAndCanCoexistWithEnvelopeFeatures) {
    std::array<float,129> p{};p[25]=110;
    const auto suggestions=explainPatchTags("DRM Pluck pluck",p);
    const auto find=[&](std::string_view tag) {
        return std::find_if(suggestions.begin(),suggestions.end(),[&](const auto& item){return item.tag==tag;});
    };
    const auto pluck=find("Pluck");ASSERT_NE(pluck,suggestions.end());
    ASSERT_EQ(pluck->reasons.size(),1u);EXPECT_EQ(pluck->reasons.front().rule,"name.word");
    EXPECT_NE(pluck->reasons.front().detail.find("pluck"),std::string::npos);
    const auto percussion=find("Percussion");ASSERT_NE(percussion,suggestions.end());
    ASSERT_EQ(percussion->reasons.size(),1u);EXPECT_EQ(percussion->reasons.front().rule,"name.prefix");
    const auto slow=find("Slow attack");ASSERT_NE(slow,suggestions.end());
    ASSERT_EQ(slow->reasons.size(),1u);EXPECT_EQ(slow->reasons.front().rule,"settings.amp-attack");
    EXPECT_EQ(inferPatchTags("Pad",std::array<float,129>{}).front(),"Pad");
    const auto multiple=explainPatchTags("BAS Bass",p);
    ASSERT_EQ(multiple.front().tag,"Bass");EXPECT_EQ(multiple.front().reasons.size(),2u);
    std::vector<std::string> labels;
    for(const auto& suggestion:suggestions) {
        EXPECT_FALSE(suggestion.reasons.empty());labels.push_back(suggestion.tag);
    }
    EXPECT_EQ(labels,inferPatchTags("DRM Pluck pluck",p));
}

TEST(PatchTagInference, WindAndSequenceNamesDoNotAssertAnEnabledArpeggiator) {
    std::array<float,129> p{};
    for(const auto& [name,tag]:std::array<std::pair<const char*,const char*>,4>{
            {{"WND Amber","Wind"},{"Soft Clarinet","Wind"},{"SEQ Copper","Sequence"},{"Copper sequence","Sequence"}}}) {
        SCOPED_TRACE(name);const auto tags=inferPatchTags(name,p);
        EXPECT_NE(std::find(tags.begin(),tags.end(),tag),tags.end());
        EXPECT_EQ(std::find(tags.begin(),tags.end(),"Arp"),tags.end());
    }
    EXPECT_EQ(inferPatchTags("SQ Copper",p),inferPatchTags("Owned",p));
    const auto bassoon=inferPatchTags("BASSoon",p);
    EXPECT_NE(std::find(bassoon.begin(),bassoon.end(),"Wind"),bassoon.end());
    EXPECT_EQ(std::find(bassoon.begin(),bassoon.end(),"Bass"),bassoon.end());
    p[59]=1;const auto tags=inferPatchTags("SEQ Copper",p);
    EXPECT_NE(std::find(tags.begin(),tags.end(),"Sequence"),tags.end());
    EXPECT_NE(std::find(tags.begin(),tags.end(),"Arp"),tags.end());
}

TEST(PatchCatalog, AutomaticTagsRecallOverridesAndManualSpellingWinsWithoutEditingSource) {
    CatalogFiles files;const auto root=files.dir/"Library";PatchCatalog catalog(root);
    const auto zip=files.bank("Owned.zip",{{"Nested/1.sy1",warm}});
    PresetImportResult result;std::string error;ASSERT_TRUE(registerSource(catalog,zip.string(),result,error))<<error;
    const auto id=catalog.patches().front().id;
    const auto text=catalog.patches().front().patch.text;
    const auto suggestions=catalog.patches().front().automaticTags;
    const auto explanation=catalog.patches().front().automaticTagExplanation("Pad");
    EXPECT_NE(explanation.find("pad"),std::string::npos);
    EXPECT_EQ(catalog.search({"","","Pad"}).size(),1u);
    ASSERT_TRUE(catalog.hideAutomaticTag(id,"Pad",error))<<error;
    EXPECT_TRUE(catalog.patches().front().automaticTagExplanation("Pad").empty());
    EXPECT_TRUE(catalog.search({"","","Pad"}).empty());
    ASSERT_TRUE(catalog.reload(error))<<error;EXPECT_TRUE(catalog.search({"","","Pad"}).empty());
    EXPECT_EQ(catalog.tagCacheStats().reused,1u);
    EXPECT_EQ(catalog.patches().front().automaticTags,suggestions);
    ASSERT_TRUE(catalog.setTags(id,"pAD, my own",error))<<error;
    auto patch=catalog.patches().front();
    EXPECT_TRUE(patch.automaticTagExplanation("pAD").empty());
    EXPECT_EQ(patch.tags,(std::vector<std::string>{"pAD","my own"}));
    const auto automatic=patch.visibleAutomaticTags();
    EXPECT_EQ(std::find(automatic.begin(),automatic.end(),"Pad"),automatic.end());
    EXPECT_EQ(catalog.search({"my own","","pad"}).size(),1u);
    ASSERT_TRUE(catalog.setTags(id,"",error));ASSERT_TRUE(catalog.reload(error));
    EXPECT_TRUE(catalog.search({"","","Pad"}).empty());
    ASSERT_TRUE(catalog.restoreAutomaticTags(id,error));
    EXPECT_EQ(catalog.search({"","","Pad"}).size(),1u);
    EXPECT_EQ(catalog.patches().front().automaticTagExplanation("Pad"),explanation);
    EXPECT_EQ(catalog.patches().front().patch.text,text);
    PatchLibrary bank;ASSERT_TRUE(bank.openFile((root/"Owned.zip").string(),error));
    EXPECT_EQ(bank.patches().front().text,warm);
}

TEST(PatchCatalog, TagEditsPreserveOtherInstancesChangesWithoutRefreshing) {
    CatalogFiles files;
    std::ofstream(files.dir / "Warm.sy1") << warm;
    PatchCatalog first(files.dir), second(files.dir);
    std::string error;
    ASSERT_TRUE(first.reload(error)) << error;
    ASSERT_TRUE(second.reload(error)) << error;
    ASSERT_EQ(first.patches().size(), 1u);
    const auto id = first.patches().front().id;

    ASSERT_TRUE(first.setTags(id, "Live", error)) << error;
    ASSERT_TRUE(second.hideAutomaticTag(id, "Pad", error)) << error;
    EXPECT_EQ(second.patches().front().tags, std::vector<std::string>{"Live"});

    ASSERT_TRUE(first.setTags(id, "Studio", error)) << error;
    EXPECT_EQ(first.patches().front().hiddenTags, std::vector<std::string>{"Pad"});
    ASSERT_TRUE(second.restoreAutomaticTags(id, error)) << error;
    EXPECT_EQ(second.patches().front().tags, std::vector<std::string>{"Studio"});

    ASSERT_TRUE(first.reload(error)) << error;
    ASSERT_EQ(first.patches().size(), 1u);
    EXPECT_EQ(first.patches().front().tags, std::vector<std::string>{"Studio"});
    EXPECT_TRUE(first.patches().front().hiddenTags.empty());
}

TEST(PatchCatalog, InferenceUsesResolvedDialsForLegacyAndContinuousSources) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root);
    ProcessorBridge bridge;std::string error;ASSERT_TRUE(bridge.loadPatch(warm,error));
    std::ofstream(root/"legacy.sy1")<<warm;
    std::ofstream(root/"continuous.sy1")<<bridge.savePatch();
    const auto state=bridge.saveState();
    PatchCatalog catalog(root);ASSERT_TRUE(catalog.reload(error))<<error;ASSERT_EQ(catalog.patches().size(),2u);
    EXPECT_EQ(catalog.patches()[0].automaticTags,catalog.patches()[1].automaticTags);
    EXPECT_EQ(bridge.saveState(),state);
}

TEST(PatchCatalog, RenameKeepsTheSavedSoundAndMovesTheLatestLibraryMetadata)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "Pads/Old.Sy1X.XML";
    fs::create_directories(source.parent_path());
    auto patch = synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch());
    patch.name = "Warm Pad";
    patch.metadata = {"author=Tester", "color=cyan"};
    patch.values[19] = 37.25f;
    std::ofstream(source, std::ios::binary) << synth1x::formatXmlPatch(patch);
    PatchCatalog browser(root), worker(root);
    std::string error, id;
    ASSERT_TRUE(browser.reload(error)) << error;
    const auto original = browser.patches().at(0);
    ASSERT_TRUE(browser.setFavorite(original.id, true, error)) << error;
    ASSERT_TRUE(browser.setTags(original.id, "Stage", error)) << error;
    ASSERT_TRUE(browser.hideAutomaticTag(original.id, "Pad", error)) << error;
    ASSERT_TRUE(browser.assignProgram(7, original.id, error)) << error;

    patch.name = "Air & Pad.v2";
    ASSERT_TRUE(worker.renamePatch(original, patch.name, id, error)) << error;
    EXPECT_FALSE(fs::exists(source));
    EXPECT_NE(id, original.id);
    ASSERT_TRUE(browser.reload(error)) << error;
    ASSERT_EQ(browser.patches().size(), 1u);
    const auto* saved = browser.findPatch(id);
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->bankId, "Pads");
    EXPECT_EQ(saved->file.filename(), "Air & Pad.v2.Sy1X.XML");
    EXPECT_EQ(saved->patch.name, patch.name);
    EXPECT_EQ(saved->patch.text, synth1x::formatContinuousPatch(patch));
    EXPECT_TRUE(saved->favorite);
    EXPECT_EQ(saved->tags, std::vector<std::string>{"Stage"});
    EXPECT_EQ(saved->hiddenTags, std::vector<std::string>{"Pad"});
    EXPECT_EQ(browser.readProgramAssignment(7, error), id);
}

TEST(PatchCatalog, RenamePreservesLegacyFormatsAndCanCorrectOnlyTheInternalTitle)
{
    ProcessorBridge processor;
    std::string error, id;
    ASSERT_TRUE(processor.loadPatch(warm, error)) << error;
    const auto text = processor.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(text));
    for (const auto& [suffix, bytes] : {std::pair{".sy1", warm}, std::pair{".SY1", text}, std::pair{".sy1x", xml}})
    {
        SCOPED_TRACE(suffix);
        CatalogFiles files;
        const auto source = files.dir / (std::string("One") + suffix);
        std::ofstream(source, std::ios::binary) << bytes;
        PatchCatalog catalog(files.dir);
        ASSERT_TRUE(catalog.reload(error)) << error;
        const auto original = catalog.patches().at(0);
        ASSERT_TRUE(catalog.setFavorite(original.id, true, error)) << error;
        ASSERT_TRUE(catalog.renamePatch(original, "One", id, error)) << error;
        EXPECT_EQ(id, original.id);
        EXPECT_EQ(catalog.patches().at(0).patch.name, "One");
        EXPECT_TRUE(catalog.patches().front().favorite);

        ASSERT_TRUE(catalog.renamePatch(catalog.patches().front(), "Two", id, error)) << error;
        EXPECT_FALSE(fs::exists(source));
        const auto renamed = readLibraryFile(files.dir / (std::string("Two") + suffix), PatchLibrary::maximumPatchBytes);
        // Compare XML by its decoded content, but require byte preservation
        // outside the title of sparse and version 200 text files.
        auto expected = isXmlPatchFile(source) ? text : bytes;
        ASSERT_NE(expected.find(original.patch.name), std::string::npos);
        expected.replace(expected.find(original.patch.name), original.patch.name.size(), "Two");
        if (isXmlPatchFile(source))
            EXPECT_EQ(synth1x::formatContinuousPatch(synth1x::parseXmlPatch(renamed)), expected);
        else
            EXPECT_EQ(renamed, expected);
    }
}

TEST(PatchCatalog, RenameRefusesInvalidNamesCollisionsAndXmlChangedAfterSelection)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "One.sy1x.xml", target = root / "Two.sy1x.xml";
    fs::create_directories(root);
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch()));
    std::ofstream(source, std::ios::binary) << xml;
    PatchCatalog catalog(root);
    std::string error, id;
    ASSERT_TRUE(catalog.reload(error)) << error;
    const auto original = catalog.patches().at(0);
    ASSERT_TRUE(catalog.canRename(original));
    for (auto name : {"", "  ", "..", "../Two", "Sub/Two", "Sub\\Two", "A\nB", "Aux", "COM1.old",
                      ".hidden", " Two", "Two ", "Two.", "A:B"})
        EXPECT_FALSE(catalog.renamePatch(original, name, id, error)) << name;
    std::ofstream(target) << "occupied";
    EXPECT_FALSE(catalog.renamePatch(original, "Two", id, error));
    EXPECT_EQ(readLibraryFile(target, 100), "occupied");
    EXPECT_EQ(readLibraryFile(source, xml.size()), xml);
    ASSERT_TRUE(fs::remove(target));

    // Even an edit that leaves all decoded dials and headers identical matters.
    const auto changed = xml + "<!-- edited elsewhere -->";
    std::ofstream(source, std::ios::binary) << changed;
    EXPECT_FALSE(catalog.renamePatch(original, "Two", id, error));
    EXPECT_EQ(readLibraryFile(source, changed.size()), changed);
    EXPECT_FALSE(fs::exists(target));
}

TEST(PatchCatalog, SavingXmlRequiresTheOriginalFileEvenAfterOverwriteConfirmation)
{
    for (const auto* filename : {"Pad.sy1x.xml", "Pad.sy1x"})
    {
        SCOPED_TRACE(filename);
        CatalogFiles files;
        const auto root = files.dir / "Library", source = root / filename;
        auto patch = synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch());
        patch.name = "Pad";
        const auto first = synth1x::formatXmlPatch(patch);
        PatchCatalog browser(root), worker(root);
        std::string id, error;
        ASSERT_TRUE(browser.saveFile(filename, first, false, id, error)) << error;
        const auto original = browser.patches().at(0);
        ASSERT_TRUE(browser.setFavorite(id, true, error)) << error;
        ASSERT_TRUE(browser.assignProgram(1, id, error)) << error;
        patch.values[19] = 51.25f;
        const auto updated = synth1x::formatXmlPatch(patch);
        ASSERT_TRUE(worker.saveLocalPatch(original, updated, id, error)) << error;
        EXPECT_EQ(id, original.id);
        EXPECT_TRUE(fs::equivalent(worker.patches().at(0).file, source));
        EXPECT_TRUE(worker.patches().at(0).favorite);
        EXPECT_EQ(worker.readProgramAssignment(1, error), id);

        EXPECT_FALSE(browser.saveLocalPatch(original, first, id, error));
        EXPECT_EQ(readLibraryFile(source, updated.size()), updated);
        ASSERT_TRUE(browser.reload(error)) << error;
        const auto selected = browser.patches().at(0);
        ASSERT_TRUE(worker.renamePatch(selected, "Moved", id, error)) << error;
        EXPECT_FALSE(browser.saveLocalPatch(selected, first, id, error));
        EXPECT_FALSE(fs::exists(source));
    }
}

TEST(PatchCatalog, StaleMetadataEditsCannotAffectAnotherSoundAtTheSamePath)
{
    CatalogFiles files;
    const auto root = files.dir / "Library";
    PatchCatalog first(root), stale(root);
    std::string id, error;
    auto patch = synth1x::parseContinuousPatch(ProcessorBridge{}.savePatch());
    patch.name = "Old Pad";
    ASSERT_TRUE(first.saveFile("Pad.sy1x.xml", synth1x::formatXmlPatch(patch), false, id, error)) << error;
    ASSERT_TRUE(stale.reload(error)) << error;
    const auto original = stale.patches().at(0);
    ASSERT_TRUE(first.renamePatch(original, "Moved", id, error)) << error;
    patch.name = "New Pad";
    ASSERT_TRUE(first.saveFile("Pad.sy1x.xml", synth1x::formatXmlPatch(patch), false, id, error)) << error;
    ASSERT_EQ(id, original.id);
    ASSERT_TRUE(first.setTags(id, "Fresh", error)) << error;
    ASSERT_TRUE(first.setFavorite(id, true, error)) << error;
    ASSERT_TRUE(first.assignProgram(3, id, error)) << error;

    EXPECT_FALSE(stale.setTags(id, "Stale", error));
    EXPECT_FALSE(stale.hideAutomaticTag(id, "Pad", error));
    EXPECT_FALSE(stale.restoreAutomaticTags(id, error));
    EXPECT_FALSE(stale.assignProgram(4, id, error));
    EXPECT_FALSE(stale.clearProgram(3, id, error));
    EXPECT_FALSE(stale.setFavorite(id, false, error));
    ASSERT_TRUE(stale.reload(error)) << error;
    const auto* fresh = stale.findPatch(id);
    ASSERT_NE(fresh, nullptr);
    EXPECT_EQ(fresh->tags, std::vector<std::string>{"Fresh"});
    EXPECT_TRUE(fresh->favorite);
    EXPECT_EQ(stale.readProgramAssignment(3, error), id);
    EXPECT_TRUE(stale.readProgramAssignment(4, error).empty());
    EXPECT_TRUE(stale.setTags(id, "Stage", error)) << error;
}

TEST(PatchCatalog, ConvertingTextPresetMovesLatestTagsFavoritesAndAssignments)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "Pads/One.SY1", target = root / "Pads/One.sy1x.xml";
    fs::create_directories(source.parent_path());
    ProcessorBridge bridge;
    std::string error, id;
    ASSERT_TRUE(bridge.loadPatch(warm, error));
    std::ofstream(source, std::ios::binary) << bridge.savePatch();
    PatchCatalog first(root), other(root), worker(root);
    ASSERT_TRUE(first.reload(error)) << error;
    const auto original = first.patches().at(0);
    ASSERT_TRUE(other.reload(error)) << error;
    ASSERT_TRUE(other.setFavorite(original.id, true, error)) << error;
    ASSERT_TRUE(other.setTags(original.id, "Stage", error)) << error;
    ASSERT_TRUE(other.hideAutomaticTag(original.id, "Pad", error)) << error;
    ASSERT_TRUE(other.assignProgram(0, original.id, error)) << error;
    ASSERT_TRUE(other.assignProgram(127, original.id, error)) << error;

    auto edited = synth1x::parseContinuousPatch(original.patch.text);
    edited.values[128] = 0.375f;
    const auto xml = synth1x::formatXmlPatch(edited);
    ASSERT_TRUE(worker.saveLocalPatch(original, xml, id, error)) << error;
    EXPECT_FALSE(fs::exists(source));
    EXPECT_EQ(readLibraryFile(target, PatchLibrary::maximumPatchBytes), xml);
    ASSERT_EQ(worker.patches().size(), 1u);
    // A stale instance must not recreate sidecars for the retired ID.
    EXPECT_FALSE(other.setFavorite(original.id, true, error));
    EXPECT_FALSE(other.setTags(original.id, "Stale", error));
    EXPECT_NE(id, original.id);
    EXPECT_EQ(worker.patches().front().id, id);
    ASSERT_TRUE(first.reload(error)) << error;
    const auto* saved = first.findPatch(id);
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->patch.text, synth1x::formatContinuousPatch(edited));
    EXPECT_TRUE(saved->favorite);
    EXPECT_EQ(saved->tags, std::vector<std::string>{"Stage"});
    EXPECT_EQ(saved->hiddenTags, std::vector<std::string>{"Pad"});
    EXPECT_EQ(first.readProgramAssignment(0, error), id);
    EXPECT_EQ(first.readProgramAssignment(127, error), id);

    // A different sound can reuse the old filename without inheriting metadata.
    std::ofstream(source) << lead;
    ASSERT_TRUE(first.reload(error)) << error;
    const auto* reused = first.findPatch(original.id);
    ASSERT_NE(reused, nullptr);
    EXPECT_FALSE(reused->favorite);
    EXPECT_TRUE(reused->tags.empty());
    EXPECT_TRUE(reused->hiddenTags.empty());
}

TEST(PatchCatalog, ConversionRefusesStaleLinkedArchivedAndLegacyPresetsOrExistingTargets)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "One.sy1", target = root / "One.sy1x.xml";
    fs::create_directories(root);
    const auto text = ProcessorBridge{}.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(text));
    std::ofstream(source, std::ios::binary) << text;
    PatchCatalog catalog(root, files.dir / "Settings");
    std::string error, id;
    ASSERT_TRUE(catalog.reload(error)) << error;
    const auto original = catalog.patches().at(0);
    EXPECT_FALSE(catalog.saveLocalPatch(original, "<broken/>", id, error));
    std::ofstream(target) << "occupied";
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    EXPECT_EQ(readLibraryFile(target, 100), "occupied");
    EXPECT_EQ(readLibraryFile(source, text.size()), text);
    ASSERT_TRUE(fs::remove(target));
    std::ofstream(source, std::ios::binary) << warm;
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    EXPECT_EQ(readLibraryFile(source, warm.size()), warm);
    ASSERT_TRUE(catalog.reload(error)) << error;
    EXPECT_FALSE(catalog.saveLocalPatch(catalog.patches().front(), xml, id, error));
    const auto bank = files.bank("Library/Bank.zip", {{"One.sy1", text}});
    const auto bankBytes = readLibraryFile(bank, PatchLibrary::maximumBankBytes);
    ASSERT_TRUE(catalog.reload(error)) << error;
    const auto matches = catalog.search({"Bank.zip"});
    ASSERT_EQ(matches.size(), 1u);
    const auto entry = catalog.patches()[matches.front()];
    ASSERT_EQ(entry.archiveEntry, "One.sy1");
    EXPECT_FALSE(catalog.canRename(entry));
    EXPECT_FALSE(catalog.saveLocalPatch(entry, xml, id, error));
    EXPECT_FALSE(catalog.renamePatch(entry, "Two", id, error));
    EXPECT_EQ(readLibraryFile(bank, bankBytes.size()), bankBytes);

    // A URL may have been linked since the Save dialog opened, with the
    // exact same bytes. Recheck the trusted index on disk.
    const DownloadedLibraryFile linked(parseLibraryUrl("https://example.org/One.sy1"), text);
    LibraryUrlCache(root, files.dir / "Settings").write(fs::canonical(source), text, true, &linked);
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    EXPECT_FALSE(catalog.renamePatch(original, "Two", id, error));
    EXPECT_FALSE(fs::exists(root / "Two.sy1"));
    EXPECT_EQ(readLibraryFile(source, text.size()), text);
    EXPECT_FALSE(fs::exists(target));
}

TEST(PatchCatalog, RenameAndConversionRollBackOnCatalogReloadFailure)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "One.sy1";
    fs::create_directories(root);
    const auto text = ProcessorBridge{}.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(text));
    std::ofstream(source, std::ios::binary) << text;
    PatchCatalog catalog(root);
    std::string error, id;
    ASSERT_TRUE(catalog.reload(error)) << error;
    const auto original = catalog.patches().at(0);
    ASSERT_TRUE(catalog.setFavorite(original.id, true, error)) << error;
    ASSERT_TRUE(catalog.setTags(original.id, "Test", error)) << error;
    ASSERT_TRUE(catalog.assignProgram(8, original.id, error)) << error;
    // A malformed managed record makes the final scan fail after publication.
    const auto broken = root / "banks/bank-broken";
    fs::create_directories(broken);
    std::ofstream(broken / "name") << "Broken";
    std::ofstream(broken / "0.name") << "Empty";
    std::ofstream(broken / "0.sy1");
    EXPECT_FALSE(catalog.renamePatch(original, "One", id, error));
    EXPECT_NE(error.find("empty patch"), std::string::npos) << error;
    EXPECT_EQ(readLibraryFile(source, text.size()), text);
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    EXPECT_NE(error.find("empty patch"), std::string::npos) << error;
    EXPECT_EQ(readLibraryFile(source, text.size()), text);
    EXPECT_FALSE(fs::exists(root / "One.sy1x.xml"));
    EXPECT_EQ(catalog.readProgramAssignment(8, error), original.id);
    fs::remove_all(broken);
    ASSERT_TRUE(catalog.reload(error)) << error;
    ASSERT_EQ(catalog.patches().size(), 1u);
    EXPECT_TRUE(catalog.patches().front().favorite);
    EXPECT_EQ(catalog.patches().front().tags, std::vector<std::string>{"Test"});
    EXPECT_TRUE(catalog.saveLocalPatch(original, xml, id, error)) << error;
}

#ifndef _WIN32
TEST(PatchCatalog, ConversionRefusesSymlinkSubstitutionWhileConfirming)
{
    CatalogFiles files;
    const auto root = files.dir / "Library", source = root / "Pads/One.sy1", outside = files.dir / "Other";
    fs::create_directories(source.parent_path());
    const auto text = ProcessorBridge{}.savePatch();
    const auto xml = synth1x::formatXmlPatch(synth1x::parseContinuousPatch(text));
    std::ofstream(source, std::ios::binary) << text;
    PatchCatalog catalog(root);
    std::string error, id;
    ASSERT_TRUE(catalog.reload(error)) << error;
    const auto original = catalog.patches().at(0);
    fs::create_symlink(files.dir / "Missing", root / "Pads/One.sy1x.xml");
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    ASSERT_TRUE(fs::is_symlink(root / "Pads/One.sy1x.xml"));
    fs::remove(root / "Pads/One.sy1x.xml");
    fs::rename(root / "Pads", outside);
    fs::create_directory_symlink(outside, root / "Pads");
    EXPECT_FALSE(catalog.saveLocalPatch(original, xml, id, error));
    EXPECT_EQ(readLibraryFile(outside / "One.sy1", text.size()), text);
    EXPECT_FALSE(fs::exists(outside / "One.sy1x.xml"));
}
#endif

TEST(PatchCatalog, LegacyManualTagSidecarsRemainReadableAndCanBePromoted) {
    CatalogFiles files;PatchCatalog catalog(files.dir/"Library");PresetImportResult result;std::string error;
    const auto zip=files.bank("Owned.zip",{{"Owned.sy1",warm}});
    ASSERT_TRUE(registerSource(catalog,zip.string(),result,error));const auto id=catalog.patches().front().id;
    ASSERT_TRUE(catalog.setTags(id,"old",error));
    for(const auto& file:fs::recursive_directory_iterator(catalog.root()/"tags"))
        if(file.is_regular_file() && file.path().extension()==".tags")std::ofstream(file.path())<<"Legacy, pAD";
    ASSERT_TRUE(catalog.reload(error));
    EXPECT_EQ(catalog.patches().front().tags,(std::vector<std::string>{"Legacy","pAD"}));
    const auto automatic=catalog.patches().front().visibleAutomaticTags();
    EXPECT_EQ(std::find(automatic.begin(),automatic.end(),"Pad"),automatic.end());
    ASSERT_TRUE(catalog.setTags(id,"",error));ASSERT_TRUE(catalog.reload(error));
    EXPECT_EQ(catalog.search({"","","Pad"}).size(),1u);
}

TEST(PatchCatalog, BrandedTagOverridesArePreservedWhenSavedWithNeutralHeader) {
    CatalogFiles files;
    PatchCatalog catalog(files.dir / "Library");
    PresetImportResult result;
    std::string error;
    const auto source = files.bank("Owned.zip", {{"Owned.sy1", warm}});
    ASSERT_TRUE(registerSource(catalog, source.string(), result, error)) << error;
    const auto id = catalog.patches().front().id;
    ASSERT_TRUE(catalog.setTags(id, "old", error)) << error;

    fs::path sidecar;
    for (const auto& file : fs::recursive_directory_iterator(catalog.root() / "tags")) {
        if (file.is_regular_file() && file.path().extension() == ".tags")
            sidecar = file.path();
    }
    ASSERT_FALSE(sidecar.empty());
    for (const auto* oldHeader : {"Synth2 tag overrides v1", "Synth1X tag overrides v1"}) {
        SCOPED_TRACE(oldHeader);
        std::ofstream(sidecar, std::ios::binary) << oldHeader << "\nCustom\nPad\n";

        ASSERT_TRUE(catalog.reload(error)) << error;
        EXPECT_EQ(catalog.patches().front().tags, (std::vector<std::string>{"Custom"}));
        EXPECT_EQ(catalog.patches().front().hiddenTags, (std::vector<std::string>{"Pad"}));
        ASSERT_TRUE(catalog.setTags(id, "Edited", error)) << error;
        {
            std::ifstream saved(sidecar, std::ios::binary);
            std::string header;
            ASSERT_TRUE(std::getline(saved, header));
            EXPECT_EQ(header, "tag overrides v1");
        }
        ASSERT_TRUE(catalog.reload(error)) << error;
        EXPECT_EQ(catalog.patches().front().tags, (std::vector<std::string>{"Edited"}));
        EXPECT_EQ(catalog.patches().front().hiddenTags, (std::vector<std::string>{"Pad"}));
    }
}

TEST(PatchCatalog, MultipleTagsMatchAllAcrossManualAndAutomaticTags) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root);
    ProcessorBridge processor;auto patch=synth1x::parseContinuousPatch(processor.savePatch());
    patch.name="Owned Pad";patch.values[45]=64;patch.values[7]=0;patch.values[25]=100;
    std::ofstream(root/"1.sy1")<<synth1x::formatContinuousPatch(patch);
    patch.values[45]=0;std::ofstream(root/"2.sy1")<<synth1x::formatContinuousPatch(patch);
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;
    const auto id=catalog.patches().front().id;ASSERT_TRUE(catalog.setTags(id,"Choice",error));
    CatalogFilter filter;filter.selectedTags={"pAD","fm","choice"};
    EXPECT_EQ(catalog.search(filter),(std::vector<std::size_t>{0}));
    filter.query="Owned";filter.favoritesOnly=true;EXPECT_TRUE(catalog.search(filter).empty());
    ASSERT_TRUE(catalog.setFavorite(id,true,error));EXPECT_EQ(catalog.search(filter).size(),1u);
    filter.selectedTags.push_back("Missing");EXPECT_TRUE(catalog.search(filter).empty());
    filter={};EXPECT_EQ(catalog.search(filter).size(),2u);
}

TEST(PatchCatalog, TagCacheReusesUnchangedSourcesAndTracksContentAdditionsAndDeletion) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root);
    const auto one=root/"one.sy1",two=root/"two.sy1";
    std::ofstream(one)<<warm;std::ofstream(two)<<bass;
    PatchCatalog catalog(root);std::string error;ASSERT_TRUE(catalog.reload(error))<<error;
    EXPECT_EQ(catalog.tagCacheStats().rebuilt,2u);EXPECT_EQ(catalog.tagCacheStats().reused,0u);
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.tagCacheStats().rebuilt,0u);
    EXPECT_EQ(catalog.tagCacheStats().reused,2u);
    PatchCatalog reopened(root);ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().reused,2u);
    const auto time=fs::last_write_time(one);const auto size=fs::file_size(one);
    auto changed=warm;changed.replace(changed.find("Warm Pad"),8,"Low Bass");
    std::ofstream(one)<<changed;fs::last_write_time(one,time);ASSERT_EQ(fs::file_size(one),size);
    ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().rebuilt,1u);
    EXPECT_EQ(reopened.tagCacheStats().reused,1u);EXPECT_TRUE(reopened.search({"","","Pad"}).empty());
    std::ofstream(root/"three.sy1")<<lead;ASSERT_TRUE(reopened.reload(error));
    EXPECT_EQ(reopened.tagCacheStats().rebuilt,1u);EXPECT_EQ(reopened.tagCacheStats().reused,2u);
    fs::remove(two);ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().rebuilt,0u);
    EXPECT_EQ(reopened.tagCacheStats().reused,2u);
    const auto cachePath = root / ".tags.cache";
    std::ifstream in(cachePath);const std::string cache{std::istreambuf_iterator<char>(in),{}};in.close();
    EXPECT_TRUE(cache.starts_with("tag cache " + std::to_string(patchTagCacheVersion) + "\n"));
    EXPECT_EQ(cache.find("Soft Bass"),std::string::npos);
    const auto id=reopened.patches().front().id;ASSERT_TRUE(reopened.setTags(id,"Keep",error));
    std::ofstream(cachePath)<<"corrupt cache";
    ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().rebuilt,2u);
    EXPECT_EQ(reopened.patches().front().tags,(std::vector<std::string>{"Keep"}));
    std::ofstream(cachePath)<<"tag cache "<<patchTagCacheVersion-1<<'\n'
        <<cache.substr(cache.find('\n')+1);
    ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().rebuilt,2u);
    fs::remove(cachePath);fs::create_directory(cachePath);
    ASSERT_TRUE(reopened.reload(error));EXPECT_EQ(reopened.tagCacheStats().rebuilt,2u);
    EXPECT_EQ(reopened.patches().front().tags,(std::vector<std::string>{"Keep"}));
}

TEST(PatchCatalog, TagCacheUpdatesChangedZipEntriesAndRecallsInvalidSourceErrors) {
    CatalogFiles files;const auto root=files.dir/"Library";fs::create_directories(root);
    auto zip=files.bank("Source.zip",{{"one.sy1",warm},{"two.sy1",bass}});
    fs::copy_file(zip,root/"Bank.zip");PatchCatalog catalog(root);std::string error;
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.tagCacheStats().rebuilt,2u);
    zip=files.bank("Source.zip",{{"one.sy1",warm},{"two.sy1","Broken\nver=999\n0,0\n"}});
    fs::copy_file(zip,root/"Bank.zip",fs::copy_options::overwrite_existing);
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.tagCacheStats().rebuilt,1u);
    EXPECT_EQ(catalog.tagCacheStats().reused,1u);EXPECT_FALSE(catalog.patches()[1].error.empty());
    const auto failure=catalog.patches()[1].error;
    ASSERT_TRUE(catalog.reload(error));EXPECT_EQ(catalog.tagCacheStats().rebuilt,0u);
    EXPECT_EQ(catalog.tagCacheStats().reused,2u);EXPECT_EQ(catalog.patches()[1].error,failure);
    EXPECT_TRUE(catalog.patches()[1].automaticTags.empty());
}

TEST(PatchCatalog, InlineBankAndTagFiltersCombineWithSearchAndFavorites)
{
    CatalogFiles files;
    for(const auto& bank : {"Bank A","Bank B"})fs::create_directories(files.dir/bank);
    std::ofstream(files.dir/"Bank A"/"one.sy1")<<"Warm One\nver=113\n19,97\n29,87\n";
    std::ofstream(files.dir/"Bank A"/"two.sy1")<<"Warm Two\nver=113\n19,97\n29,87\n";
    std::ofstream(files.dir/"Bank B"/"three.sy1")<<"Warm Three\nver=113\n19,97\n29,87\n";
    PatchCatalog catalog(files.dir);std::string error;
    ASSERT_TRUE(catalog.reload(error))<<error;
    ASSERT_EQ(catalog.patches().size(),3u);
    for(const auto& patch:catalog.patches())
    {
        ASSERT_TRUE(catalog.setFavorite(patch.id,true,error));
        ASSERT_TRUE(catalog.setTags(patch.id,patch.patch.name=="Warm Two" ? "Choice, Glass" : "Choice, Velvet",error));
    }
    CatalogFilter filter;filter.query="warm";filter.favoritesOnly=true;filter.selectedTags={"Choice"};
    ASSERT_EQ(catalog.search(filter).size(),3u);
    filter.bankId="Bank A";
    ASSERT_EQ(catalog.search(filter).size(),2u);
    ASSERT_TRUE(synth1x::editor::editorToggleLibraryTag(filter.selectedTags,"Velvet"));
    const auto matches=catalog.search(filter);
    ASSERT_EQ(matches.size(),1u);EXPECT_EQ(catalog.patches()[matches[0]].patch.name,"Warm One");
    EXPECT_EQ(filter.query,"warm");EXPECT_TRUE(filter.favoritesOnly);EXPECT_EQ(filter.bankId,"Bank A");
    EXPECT_EQ(filter.selectedTags,(std::vector<std::string>{"Choice","Velvet"}));
    ASSERT_TRUE(synth1x::editor::editorToggleLibraryTag(filter.selectedTags,"velvet"));
    EXPECT_EQ(catalog.search(filter).size(),2u);
}

TEST(PatchCatalog, BatchRegistrationCollectsAllFilesAndSharesConflictDecisions)
{
    CatalogFiles files;
    PatchCatalog catalog(files.dir/"Library");
    const auto a=files.bank("A.zip",{{"1.sy1",warm}}).string();
    const auto b=files.bank("B.zip",{{"1.sy1",bass}}).string();
    PresetImportResult result;
    int prompts=0;
    const auto skip=[&](const auto&){ ++prompts; return ConflictChoice{FileConflict::skip,true}; };
    ASSERT_FALSE(catalog.registerBatch({a,"invalid.txt",b},skip,result));
    ASSERT_TRUE(result.catalogReady);
    EXPECT_EQ(result.imported,2u);
    EXPECT_EQ(result.ids.size(),2u);
    EXPECT_EQ(result.errors.size(),1u);
    EXPECT_EQ(prompts,0);
    ASSERT_TRUE(catalog.registerBatch({a,b},skip,result));
    EXPECT_EQ(prompts,1);
    EXPECT_EQ(result.skipped,2u);
    EXPECT_TRUE(result.ids.empty());
}

TEST(PatchCatalog, PickedCopiesSurviveTemporaryFilesAndASecondInstanceCanRecallEdits)
{
    CatalogFiles shared;
    const auto library = shared.dir / "Library";
    PatchCatalog first(library, shared.dir);
    PatchCatalog other(library, shared.dir);
    std::string error;
    ASSERT_TRUE(other.reload(error)) << error;
    {
        CatalogFiles staging;
        const auto folder = staging.dir / "User";
        fs::create_directories(folder / "Pads");
        std::ofstream(folder / "Pads/1.sy1") << warm;
        std::ofstream(folder / "notes.txt") << "ignored";
        std::ofstream(staging.dir / "2.sy1") << lead;
        const auto zip = staging.bank("Keys.zip", {{"Keys/3.sy1", bass}});
        PresetImportResult result;
        ASSERT_TRUE(first.registerBatch({folder.string(), (staging.dir / "2.sy1").string(), zip.string()},
            {}, result));
        ASSERT_EQ(result.imported, 3u);
        EXPECT_EQ(result.ids.size(), 3u);
    }
    ASSERT_TRUE(other.reload(error)) << error;
    ASSERT_EQ(other.patches().size(), 3u);
    EXPECT_TRUE(fs::exists(library / "User/Pads/1.sy1"));
    EXPECT_FALSE(fs::exists(library / "User/notes.txt"));
    EXPECT_TRUE(fs::exists(library / "Keys.zip"));
    ProcessorBridge bridge;
    ASSERT_TRUE(bridge.loadPatch(lead, error)) << error;
    bridge.setNormalizedValue(19, 0.51);
    auto edited = synth1x::parseContinuousPatch(bridge.savePatch());
    edited.name = "New Lead";
    const auto text = synth1x::formatXmlPatch(edited);
    std::string id;
    const auto destination = synth1x::editor::libraryPresetPath(edited.name, "Live/Leads");
    EXPECT_EQ(destination, "Live/Leads/New Lead.sy1x.xml");
    ASSERT_TRUE(other.saveFile(destination, text, false, id, error)) << error;
    ASSERT_TRUE(other.setFavorite(id, true, error)) << error;
    ASSERT_TRUE(other.setTags(id, "Live", error)) << error;
    ASSERT_TRUE(other.assignProgram(42, id, error)) << error;
    ASSERT_TRUE(first.reload(error)) << error;
    const auto* saved = first.findPatch(id);
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->patch.text, synth1x::formatContinuousPatch(edited));
    EXPECT_TRUE(saved->favorite);
    EXPECT_EQ(saved->tags, (std::vector<std::string>{"Live"}));
    EXPECT_EQ(first.readProgramAssignment(42, error), id);
    EXPECT_EQ(first.patches().size(), 4u);
}
