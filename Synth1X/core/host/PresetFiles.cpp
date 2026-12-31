#include "PresetFiles.h"
#include "SessionLimits.h"
#include "ProcessorBridge.h"
#include "PatchLibrary.h"
#include "LibraryCapacity.h"
#include "LibraryUrlCache.h"
#include "LibraryValidation.h"
#include "patch/PatchFormat.h"
#include "patch/PatchLoader.h"
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace synth1x::host
{
namespace fs = std::filesystem;
std::string PresetFiles::identity(const std::string &path, const std::string &entry)
{
    return std::to_string(path.size()) + ":" + path + entry;
}
namespace
{
bool inside(const fs::path &parent, const fs::path &child)
{
    auto p = fs::weakly_canonical(parent), c = fs::weakly_canonical(child);
    auto pi = p.begin(), ci = c.begin();
    for (; pi != p.end(); ++pi, ++ci)
        if (ci == c.end() || *pi != *ci)
            return false;
    return true;
}
std::string validate(const std::string &text)
{
    ProcessorBridge validator;
    std::string error;
    resolveLibraryPatch(validator, text, error);
    return error;
}
void validateWrite(const fs::path& path, const std::string& text)
{
    if (isLibraryArchive(libraryFileKind(path)))
    {
        PatchLibrary bank;
        std::string error;
        if (!bank.openSource(path, text, error))
            throw std::runtime_error(error);
        ProcessorBridge scratch;
        for (const auto& entry : bank.patches())
            if (entry.error.empty() && resolveLibraryPatch(scratch, entry.text, error))
                return;
        throw std::runtime_error("The bank contains no readable Synth1 sounds.");
    }
    if (isXmlPatchFile(path) != isXmlPatch(text))
        throw std::runtime_error("The patch format does not match the filename extension.");
    if (auto failure = validate(text); !failure.empty())
        throw std::runtime_error(failure);
}
// Bump this revision when archive decoding or catalog entry construction changes.
constexpr std::string_view archiveCacheHeader = "archive cache 4\n";
constexpr std::size_t archiveCacheLimit = 128u * 1024u * 1024u;
void appendArchiveField(std::string& record, std::string_view field)
{
    for (unsigned shift = 0; shift < 32; shift += 8)
        record.push_back(static_cast<char>((field.size() >> shift) & 0xffu));
    record.append(field);
}
std::string_view takeArchiveField(std::string_view& record)
{
    if (record.size() < 4)
        throw std::runtime_error("Truncated archive cache field.");
    std::uint32_t size = 0;
    for (unsigned i = 0; i < 4; ++i)
        size |= static_cast<std::uint32_t>(static_cast<unsigned char>(record[i])) << (8 * i);
    record.remove_prefix(4);
    if (size > record.size())
        throw std::runtime_error("Invalid archive cache field size.");
    const auto field = record.substr(0, size);
    record.remove_prefix(size);
    return field;
}

// Records store the archive path, its compressed-byte digest and a checked
// snapshot of the entries. File metadata alone cannot identify archive contents.
class ArchiveScanCache
{
public:
    void load(const fs::path& root)
    {
        path = root / ".archives.cache";
        try
        {
            if (!fs::is_regular_file(fs::symlink_status(path)))
                return;
            previous = readLibraryFile(path, archiveCacheLimit);
            if (!previous.starts_with(archiveCacheHeader))
                return;
            std::string_view remaining(previous);
            remaining.remove_prefix(archiveCacheHeader.size());
            while (!remaining.empty())
            {
                const auto relative = takeArchiveField(remaining);
                const auto snapshot = takeArchiveField(remaining);
                if (relative.empty() || records.size() == 100000 ||
                    !records.emplace(relative, snapshot).second)
                    throw std::runtime_error("Invalid archive cache index.");
            }
        }
        catch (const std::exception&)
        {
            records.clear();
        }
    }

    std::optional<std::vector<UserPreset>> restore(std::string_view relative,
        const fs::path& file, const LibraryDigest& source)
    {
        const auto found = records.find(relative);
        if (found == records.end())
            return std::nullopt;
        const auto snapshot = found->second;
        const std::string_view sourceKey(source.data(), source.size());
        if (snapshot.size() <= 2 * source.size() || !snapshot.starts_with(sourceKey))
            return std::nullopt;
        auto payload = snapshot.substr(2 * source.size());
        const auto checksum = libraryDigest(payload);
        if (snapshot.substr(source.size(), checksum.size()) != std::string_view(checksum.data(), checksum.size()))
            return std::nullopt;
        try
        {
            std::vector<UserPreset> patches;
            const std::string relativePath(relative);
            std::size_t total = 0;
            while (!payload.empty())
            {
                const auto entry = takeArchiveField(payload);
                const auto name = takeArchiveField(payload);
                const auto text = takeArchiveField(payload);
                const auto error = takeArchiveField(payload);
                if (patches.size() == PatchLibrary::maximumPatches || entry.empty() ||
                    name.size() > PatchLibrary::maximumNameBytes || text.empty() || text.size() > PatchLibrary::maximumPatchBytes ||
                    text.size() > PatchLibrary::maximumBankBytes - total)
                    return std::nullopt;
                total += text.size();
                const std::string archiveEntry(entry);
                patches.push_back({PresetFiles::identity(relativePath, archiveEntry), std::string(name),
                    relativePath + " / " + archiveEntry, archiveEntry, std::string(text),
                    std::string(error), file, static_cast<int>(patches.size())});
            }
            keep(relative, snapshot);
            return patches;
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    void store(std::string_view relative, const LibraryDigest& source, std::span<const UserPreset> patches)
    {
        std::size_t size = relative.size() + 8 + 2 * source.size();
        for (const auto& patch : patches)
        {
            size += patch.archiveEntry.size() + patch.name.size() + patch.text.size() + patch.error.size() + 16;
            if (size > archiveCacheLimit - updated.size())
                return;
        }
        std::string snapshot(source.data(), source.size());
        snapshot.resize(2 * source.size());
        snapshot.reserve(size - relative.size() - 8);
        for (const auto& patch : patches)
        {
            appendArchiveField(snapshot, patch.archiveEntry);
            appendArchiveField(snapshot, patch.name);
            appendArchiveField(snapshot, patch.text);
            appendArchiveField(snapshot, patch.error);
        }
        const auto checksum = libraryDigest(std::string_view(snapshot).substr(2 * source.size()));
        std::copy(checksum.begin(), checksum.end(), snapshot.begin() + source.size());
        keep(relative, snapshot);
    }

    void publish() const
    {
        if (!path.empty() && updated != previous && (updated != archiveCacheHeader || !previous.empty()))
        {
            std::string ignored;
            writeLibraryFile(path, updated, true, ignored);
        }
    }

private:
    void keep(std::string_view relative, std::string_view snapshot)
    {
        if (relative.size() + snapshot.size() + 8 > archiveCacheLimit - updated.size())
            return;
        appendArchiveField(updated, relative);
        appendArchiveField(updated, snapshot);
    }

    fs::path path;
    std::string previous, updated{archiveCacheHeader};
    std::unordered_map<std::string_view, std::string_view> records;
};

} // namespace
PresetFiles::PresetFiles(fs::path directory, fs::path userSettings)
    : root(fs::weakly_canonical(fs::absolute(std::move(directory)))), settings(std::move(userSettings))
{
}
bool PresetFiles::isManagedBank(const fs::path &directory, const fs::path &bank)
{
    return bank.parent_path().lexically_normal() == (directory / "banks").lexically_normal() &&
           libraryPathUtf8(bank.filename()).starts_with("bank-") && fs::is_directory(fs::symlink_status(bank)) &&
           fs::is_regular_file(fs::symlink_status(bank / "name"));
}
bool PresetFiles::isManagedPatch(const fs::path &directory, const fs::path &file)
{
    if (libraryExtension(file) != ".sy1" || !fs::is_regular_file(fs::symlink_status(file)))
        return false;
    const auto bank = file.parent_path();
    if (!isManagedBank(directory, bank))
        return false;
    const auto key = libraryPathUtf8(file.stem());
    if (key.empty() || key.size() > std::to_string(PatchLibrary::maximumPatches - 1).size() || key.find_first_not_of("0123456789") != std::string::npos ||
        std::stoi(key) >= static_cast<int>(PatchLibrary::maximumPatches))
        return false;
    return fs::is_regular_file(fs::symlink_status(bank / (key + ".name")));
}
bool PresetFiles::scan(std::string &error, bool validateSources, std::size_t* reusedArchives, LibrarySize used)
{
    try
    {
        fs::create_directories(root);
        const bool useArchiveCache = reusedArchives && !validateSources;
        ArchiveScanCache archiveCache;
        std::size_t archiveHits = 0;
        if (useArchiveCache)
            archiveCache.load(root);
        std::vector<UserPreset> next;
        std::string skipped;
        for (const auto& file : librarySources(root))
        {
            if (isManagedPatch(root, file))
                continue;
            const auto relative = libraryPathUtf8(file.lexically_relative(root));
            const auto kind = libraryFileKind(file);
            const auto admit = [&](LibrarySize size) {
                if (used.include(size)) return true;
                if (skipped.empty()) skipped = "Library limit reached. Skipped " + relative;
                return false;
            };
            PatchLibrary bank;
            std::string failure;
            auto data = PatchLibrary::readSource(file, failure);
            std::optional<LibraryDigest> digest;
            if (useArchiveCache && isLibraryArchive(kind) && !data.empty())
            {
                digest = libraryDigest(data);
                if (auto cached = archiveCache.restore(relative, file, *digest))
                {
                    if (!admit(LibrarySize::bank(*cached))) continue;
                    for (auto& patch : *cached)
                        next.push_back(std::move(patch));
                    ++archiveHits;
                    continue;
                }
            }
            if (data.empty() || !bank.openSource(file, std::move(data), failure))
            {
                if (!admit({1, 0})) continue;
                next.push_back(
                    {identity(relative), libraryPathUtf8(libraryStem(file)), relative, {}, {}, failure, file});
                continue;
            }
            if (!admit(LibrarySize::bank(bank.patches()))) continue;
            const auto start = next.size();
            int ordinal = 0;
            for (const auto &patch : bank.patches())
            {
                auto docName = patch.name;
                const auto& entry = patch.entry;
                auto problem = patch.error;
                if (problem.empty())
                {
                    try
                    {
                        std::string name;
                        if (isXmlPatch(patch.text)) name = parseXmlPatch(patch.text).name;
                        else if (isContinuousPatch(patch.text)) name = parseContinuousPatch(patch.text).name;
                        else name = parsePatchDocument(patch.text).name;
                        if (!name.empty()) docName = std::move(name);
                    }
                    catch (const std::exception&)
                    {
                        // Validation below reports invalid legacy sources.
                    }
                }
                if (problem.empty() && validateSources) problem = validate(patch.text);
                if (docName.size() > PatchLibrary::maximumNameBytes)
                {
                    docName = libraryPathUtf8(file.filename());
                    problem = "The patch name exceeds the library name limit.";
                }
                next.push_back({identity(relative, entry), docName, relative + (entry.empty() ? "" : " / " + entry), entry,
                        patch.text, problem, file});
                next.back().program = ordinal++;
            }
            if (digest)
                archiveCache.store(relative, *digest, std::span<const UserPreset>(next).subspan(start));
        }
        std::sort(next.begin(), next.end(),
                  [](const auto &a, const auto &b)
                  {
                      if (naturalLibraryPathLess(a.location, b.location))
                          return true;
                      if (naturalLibraryPathLess(b.location, a.location))
                          return false;
                      return a.id < b.id;
                  });
        archiveCache.publish();
        items.swap(next);
        warning = std::move(skipped);
        if (reusedArchives)
            *reusedArchives = archiveHits;
        error.clear();
        return true;
    }
    catch (const std::exception &e)
    {
        error = e.what();
        return false;
    }
}
PresetImportResult PresetFiles::import(const fs::path &inputSource, const ResolveConflict &resolve)
{
    PresetImportResult result;
    LibraryWriteBatch batch;
    auto registered = copySources(inputSource, resolve, result, batch);
    batch.unlock();
    std::string failure;
    if (!scan(failure))
        result.errors.push_back(failure);
    else
        result.collect(items, std::move(registered), !warning.empty());
    return result;
}
std::unordered_set<fs::path> PresetFiles::copySources(const fs::path &inputSource, const ResolveConflict &resolve,
                                                     PresetImportResult &result, LibraryWriteBatch& batch,
                                                     const DownloadedLibraryFile* download)
{
    std::vector<fs::path> files;
    std::unordered_set<fs::path> registered;
    try
    {
        const auto source = fs::weakly_canonical(inputSource);
        bool directory = fs::is_directory(source);
        if (directory && source != root && inside(source, root))
            throw std::runtime_error("The source folder contains the preset directory.");
        if (directory)
        {
            for (const auto &e :
                 fs::recursive_directory_iterator(source, fs::directory_options::skip_permission_denied))
                if (!e.is_symlink() && e.is_regular_file() && libraryFileKind(e.path()) != LibraryFileKind::unsupported)
                    files.push_back(e.path());
        }
        else
        {
            if (libraryFileKind(source) == LibraryFileKind::unsupported)
                throw std::runtime_error("Choose a .sy1, .sy1x.xml or .sy1x file, ZIP, RAR, 7z or folder.");
            files.push_back(source);
        }
        std::sort(files.begin(), files.end());
        bool all = false;
        FileConflict policy = FileConflict::keepBoth;
        const LibraryUrlCache cache(root, settings);
        for (const auto &file : files)
        {
            try
            {
                fs::path destination;
                if (!download && inside(root, file))
                    destination = fs::weakly_canonical(file);
                else
                {
                    auto relative =
                        directory ? source.filename() / file.lexically_relative(source) : file.filename();
                    destination = root / relative;
                    if (!inside(root, destination))
                        throw std::runtime_error("Destination escapes the preset directory.");
                    bool replace = false;
                    if (fs::exists(destination))
                    {
                        if (!all) batch.unlock();
                        auto choice = all ? ConflictChoice{policy, true} : resolve(destination);
                        policy = choice.action;
                        all = choice.applyToAll;
                        if (policy == FileConflict::skip)
                        {
                            ++result.skipped;
                            continue;
                        }
                        if (policy == FileConflict::keepBoth)
                        {
                            const auto stem = libraryStem(destination);
                            const auto suffix = destination.filename().native().substr(stem.native().size());
                            for (unsigned n = 2; fs::exists(destination); ++n)
                            {
                                auto sibling = stem;
                                sibling += " (" + std::to_string(n) + ")";
                                sibling += suffix;
                                destination.replace_filename(sibling);
                            }
                        }
                        else
                            replace = true;
                    }
                    const auto bytes = readLibraryFile(file, PatchLibrary::maximumBankBytes);
                    // New imports may appear as error rows. A replacement
                    // must contain at least one usable sound.
                    if (replace && !download)
                        validateWrite(file, bytes);
                    cache.write(destination, bytes, replace, download, &batch);
                }
                registered.insert(std::move(destination));
            }
            catch (const std::exception &e)
            {
                result.errors.push_back(libraryPathUtf8(file) + ": " + e.what());
            }
        }
    }
    catch (const std::exception &e)
    {
        result.errors.push_back(e.what());
    }
    return registered;
}
bool PresetFiles::save(const fs::path &relative, const std::string &text, bool replace, std::string &id,
                       std::string &error)
{
    return writePreset(relative, text, replace, id, error) && scan(error);
}

bool PresetFiles::createLibraryFile(const fs::path& path, const std::string& text, std::string& error)
{
    return writeLibraryFile(path, text, false, error);
}
bool PresetFiles::writePreset(const fs::path &relative, const std::string &text, bool replace, std::string &id,
                              std::string &error)
{
    try
    {
        if (relative.empty() || relative.is_absolute() || libraryFileKind(relative) != LibraryFileKind::patch ||
            !inside(root, root / relative))
            throw std::runtime_error("Save a .sy1x.xml file inside the preset directory.");
        if (!exportCopy(root / relative, text, replace, error))
            return false;
        id = identity(libraryPathUtf8((root / relative).lexically_normal().lexically_relative(root)));
        return true;
    }
    catch (const std::exception &e)
    {
        error = e.what();
        return false;
    }
}
bool PresetFiles::exportCopy(const fs::path& destination, const std::string& text, bool replace,
                             std::string& error) const
{
    try
    {
        if (!destination.is_absolute() || libraryFileKind(destination) != LibraryFileKind::patch)
            throw std::runtime_error("Choose a .sy1x.xml file.");
        validateWrite(destination, text);
        // The file picker can also select a linked preset inside the library.
        LibraryUrlCache(root, settings).write(destination, text, replace);
        error.clear();
        return true;
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return false;
    }
}

bool PresetFiles::saveStandaloneState(const std::vector<uint8_t> &bytes, std::string &error)
{
    return writeLibraryFile(settingsDirectory() / "standalone.state", std::string(bytes.begin(), bytes.end()), true,
                     error);
}
std::vector<uint8_t> PresetFiles::loadStandaloneState()
{
    try
    {
        auto text = readLibraryFile(settingsDirectory() / "standalone.state",maximumSessionBytes);
        if (text.size() > maximumSessionBytes)
            return {};
        return {text.begin(), text.end()};
    }
    catch (const std::exception &)
    {
        return {};
    }
}

} // namespace synth1x::host
