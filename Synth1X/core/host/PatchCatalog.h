#pragma once
#include "PatchLibrary.h"
#include "PresetFiles.h"
#include "LibraryUrlCache.h"
#include "PatchTagInference.h"
#include <array>
#include <filesystem>
#include <utility>

namespace synth1x::host {
struct CatalogPatch {
    std::string id, bankId, bankName;
    LibraryPatch patch;
    int program = 0;
    bool favorite = false;
    std::vector<std::string> tags;
    std::filesystem::path file;
    std::string archiveEntry, error, location;
    std::vector<PatchTagSuggestion> automaticTags;
    std::vector<std::string> hiddenTags;
    // XML is converted to compact text in the catalog. Keep the on-disk
    // identity so an external edit cannot be lost during a rename.
    LibraryDigest xmlDigest{};
    bool matchesFile(const std::string& bytes) const;
    std::filesystem::path renamedFile(const std::string& name) const;
    std::vector<std::string> visibleAutomaticTags() const;
    std::string automaticTagExplanation(std::string_view tag) const;
    std::vector<std::string> allTags() const;

};
struct CatalogBank { std::string id, name; };
struct CatalogFilter {
    std::string query, bankId, tag;
    bool favoritesOnly = false;
    bool registeredOnly = false;
    std::vector<std::string> registeredIds;
    std::vector<std::string> selectedTags; // All selected tags must match.
};
struct TagCacheStats { std::size_t reused=0, rebuilt=0, reusedArchives=0; };

// Persistent library for the control thread. Filesystem work never enters ProcessorBridge or
// the render callback. Callers supply the platform's user application-data path.
class PatchCatalog {
public:
    explicit PatchCatalog(std::filesystem::path directory = {}, std::filesystem::path settings = {})
        : directory(std::move(directory)), settings(std::move(settings)) {}
    static constexpr std::size_t maximumCatalogPatches = LibrarySize::maximumPatches;
    static constexpr std::size_t maximumCatalogBytes = LibrarySize::maximumBytes;
    static constexpr int programCount = 128;
    static std::filesystem::path userDirectory();
    static std::vector<std::string> splitTags(const std::string& text);
    static std::string tagText(const std::vector<std::string>& tags);
    bool reload(std::string& error);
    const std::string& scanWarning() const noexcept { return warning; }
    bool registerBatch(const std::vector<std::string>&, const ResolveConflict&, PresetImportResult&,
                       const DownloadedLibraryFile* download = nullptr);
    bool registerFiles(const std::string&, const ResolveConflict&, PresetImportResult&);
    bool saveFile(const std::filesystem::path&, const std::string&, bool replace, std::string& id, std::string& error);
    // Explicit Save only. The caller keeps the original selection across the confirmation dialog.
    bool replaceTextPatch(const CatalogPatch& original, const std::string& xml, std::string& id, std::string& error);
    bool canRename(const CatalogPatch& patch) const;
    bool renamePatch(const CatalogPatch& original, const std::string& name, std::string& id, std::string& error);
    bool setFavorite(const std::string& id, bool favorite, std::string& error);
    std::string readProgramAssignment(int number, std::string& error) const;
    bool readProgramAssignments(std::array<std::string, programCount>&, std::string& error) const;
    bool assignProgram(int number, const std::string& id, std::string& error);
    bool clearProgram(int number, const std::string& expectedId, std::string& error);
    const CatalogPatch* findPatch(const std::string& id) const noexcept;
    bool setTags(const std::string& id, const std::string& tags, std::string& error);
    bool hideAutomaticTag(const std::string& id,const std::string& tag,std::string& error);
    bool restoreAutomaticTags(const std::string& id,std::string& error);
    const std::vector<CatalogPatch>& patches() const noexcept { return entries; }
    const std::vector<LibraryUrlSource>& urlSources() const noexcept { return urls; }
    bool linked(const std::filesystem::path& file) const { return linkedFiles.contains(file); }
    void updateRegistration(CatalogFilter& filter, const PatchCatalog& previous) const;
    const TagCacheStats& tagCacheStats() const noexcept { return cacheStats; }
    const std::filesystem::path& root() const noexcept { return directory; }
    std::vector<CatalogBank> banks() const;
    std::vector<std::size_t> search(const CatalogFilter& filter) const;
private:
    bool replaceLocalPatch(const CatalogPatch& original, const std::filesystem::path& destination,
                           const std::string* convertedXml, std::string& id, std::string& error);
    std::filesystem::path directory, settings;
    std::vector<LibraryUrlSource> urls;
    std::unordered_set<std::filesystem::path> linkedFiles;
    std::vector<CatalogPatch> entries;
    TagCacheStats cacheStats;
    std::string warning;
};
}
