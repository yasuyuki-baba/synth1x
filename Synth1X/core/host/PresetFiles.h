#pragma once
#include "LibraryFiles.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace synth1x::host
{
class DownloadedLibraryFile;
class LibraryWriteBatch;
struct UserPreset
{
    std::string id, name, location, archiveEntry, text, error;
    std::filesystem::path file;
    int program = 0;
};
enum class FileConflict
{
    replace,
    keepBoth,
    skip
};
struct ConflictChoice
{
    FileConflict action = FileConflict::keepBoth;
    bool applyToAll = false;
};
using ResolveConflict = std::function<ConflictChoice(const std::filesystem::path &)>;
struct PresetImportResult
{
    std::vector<std::string> ids;
    std::vector<std::string> errors;
    std::size_t imported = 0, skipped = 0;
    bool catalogReady = false;

    // An existing bank can be selected in place even if the scan excluded
    // it. Count each admitted file once and retain all its sound IDs.
    void collect(const auto& entries, std::unordered_set<std::filesystem::path> sources, bool atLimit)
    {
        for (const auto& entry : entries)
        {
            if (!sources.contains(entry.file)) continue;
            ids.push_back(entry.id);
            if (!entry.error.empty()) errors.push_back(entry.location + ": " + entry.error);
        }
        imported = sources.size();
        if (!atLimit) return;
        for (const auto& entry : entries)
            sources.erase(entry.file);
        imported -= sources.size();
        skipped += sources.size();
        for (const auto& file : sources)
            errors.push_back("Library limit reached. Skipped " + libraryPathUtf8(file.filename()));
    }
};
// File operations are non-RT. Archives remain intact and are never extracted.
class PresetFiles
{
  public:
    explicit PresetFiles(std::filesystem::path root, std::filesystem::path settings = {});
    // A catalog scan supplies a counter to enable its disposable archive cache.
    bool scan(std::string &error, bool validateSources = true, std::size_t* reusedArchives = nullptr,
              LibrarySize used = {});
    const std::string& scanWarning() const { return warning; }
    PresetImportResult import(const std::filesystem::path &source, const ResolveConflict &resolve);
    bool save(const std::filesystem::path &relative, const std::string &text, bool replace, std::string &id,
              std::string &error);
    // Write a standalone copy without changing library identity or scanning the destination.
    bool exportCopy(const std::filesystem::path& destination, const std::string& text, bool replace,
                    std::string& error) const;
    const std::vector<UserPreset> &entries() const { return items; }
    const std::filesystem::path &directory() const { return root; }
    static std::string identity(const std::string& path, const std::string& entry = {});
    // Recognize only actual legacy records, not folders merely named banks/tags/favorites.
    static bool isManagedBank(const std::filesystem::path& root, const std::filesystem::path& bank);
    static bool isManagedPatch(const std::filesystem::path& root, const std::filesystem::path& file);
    static std::filesystem::path defaultDirectory();
    static std::filesystem::path settingsDirectory();
    static std::filesystem::path configuredDirectory(const std::filesystem::path& directory = settingsDirectory());
    static float loadDefaultEditorScale(const std::filesystem::path& directory);
    static bool saveDefaultEditorScale(const std::filesystem::path& directory, float scale, std::string& error);
    static bool loadSynthSectionTabs(const std::filesystem::path& directory);
    static bool saveSynthSectionTabs(const std::filesystem::path& directory, bool enabled, std::string& error);
    static bool saveStandaloneState(const std::vector<uint8_t> &, std::string &error);
    static std::vector<uint8_t> loadStandaloneState();
    static bool configureDirectory(const std::filesystem::path &, std::string &error,
                                   const std::filesystem::path& directory = {});

  private:
    friend class PatchCatalog;
    static bool createLibraryFile(const std::filesystem::path&, const std::string&, std::string& error);
    // The catalog refreshes after the write and uses its validated entries to report imports.
    std::unordered_set<std::filesystem::path> copySources(const std::filesystem::path &, const ResolveConflict &,
                                                          PresetImportResult &, LibraryWriteBatch&,
                                                          const DownloadedLibraryFile* = nullptr);
    bool writePreset(const std::filesystem::path &, const std::string &, bool replace, std::string &id,
                     std::string &error);
    std::filesystem::path root, settings;
    std::vector<UserPreset> items;
    std::string warning;
};
} // namespace synth1x::host
