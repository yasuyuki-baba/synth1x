#include "LibraryUrlCache.h"
#include "LibraryCapacity.h"
#include "PresetFiles.h"
#include "SettingsWriteLock.h"
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace synth1x::host
{
namespace fs = std::filesystem;
namespace
{
constexpr std::size_t indexLimit = 4 * 1024 * 1024;
constexpr std::string_view header = "Synth1X URL sources 1\n";

std::string fingerprint(std::string_view bytes)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string text;
    for (unsigned char c : libraryDigest(bytes))
    {
        text += digits[c >> 4];
        text += digits[c & 15];
    }
    return text;
}

fs::path sourceIndex(const fs::path& home, const fs::path& root)
{
    // An iOS container can move between launches.
    const auto key = root == home / "Library" ? "default" : fingerprint(libraryPathUtf8(root));
    return home / "UrlSources" / (key + ".txt");
}

LibraryValidators safeValidators(LibraryValidators headers)
{
    // A server-supplied value becomes a request header on a later launch.
    for (auto* value : {&headers.etag, &headers.lastModified})
        if (value->size() > 4096 || !std::all_of(value->begin(), value->end(),
                [](unsigned char c) { return c >= 32 && c <= 126; }))
            value->clear();
    return headers;
}

bool checkFile(const fs::path& file, const LibraryUrlSource& source)
{
    const auto status = fs::symlink_status(file);
    if (!fs::exists(status))
        return false;
    if (!fs::is_regular_file(status) ||
        fingerprint(readLibraryFile(file, parseLibraryUrl(source.url).limit)) != source.digest)
        throw std::runtime_error("The local file has changed. Unlink the URL to keep your edits.");
    return true;
}

auto currentRecord(std::vector<LibraryUrlSource>& records, const LibraryUrlSource& expected)
{
    const auto match = std::find(records.begin(), records.end(), expected);
    if (match == records.end())
        throw std::runtime_error("The URL registration changed in another instance.");
    return match;
}
}

LibraryUrlCache::LibraryUrlCache(const fs::path& library, const fs::path& settings)
{
    if (library.empty())
        throw std::runtime_error("The library folder is unavailable.");
    root = fs::weakly_canonical(fs::absolute(library));
    const auto home = fs::weakly_canonical(settings.empty() ? PresetFiles::settingsDirectory() : settings);
    index = sourceIndex(home, root);
}

void LibraryUrlCache::restoreMovedLibrary(const fs::path& bookmarkedRoot) const
{
    // Use the original canonical name recorded in trusted settings. The old
    // path may no longer exist or may now point at a different directory.
    if (!bookmarkedRoot.is_absolute() || bookmarkedRoot == root) return;
    const auto folder = index.parent_path();
    const auto previous = sourceIndex(folder.parent_path(), bookmarkedRoot);
    if (!fs::exists(folder)) return;
    const SettingsWriteLock lock(folder);
    const auto status = fs::symlink_status(previous);
    if (!fs::exists(status)) return; // Another instance may already have moved it.
    if (!fs::is_regular_file(status) || fs::exists(fs::symlink_status(index)))
        throw std::runtime_error("Cannot move the URL list. Both libraries' settings were preserved.");
    fs::rename(previous, index);
}

std::vector<LibraryUrlSource> LibraryUrlCache::sources() const
{
    std::vector<LibraryUrlSource> records;
    const auto status = fs::symlink_status(index);
    if (!fs::exists(status))
        return records;
    if (!fs::is_regular_file(status))
        throw std::runtime_error("Cannot read the library URL list.");
    auto data = readLibraryFile(index, indexLimit);
    if (!data.starts_with(header) || data.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid library URL list.");
    std::istringstream in(data.substr(header.size()));
    std::unordered_set<fs::path> names;
    while (in >> std::ws && !in.eof())
    {
        LibraryUrlSource record;
        std::string name;
        if (!(in >> std::quoted(name) >> std::quoted(record.url) >> record.digest
                 >> std::quoted(record.validators.etag) >> std::quoted(record.validators.lastModified)))
            throw std::runtime_error("Invalid library URL record.");
        record.filename = fs::path(std::u8string(name.begin(), name.end()));
        const auto source = parseLibraryUrl(record.url);
        if (record.filename != record.filename.filename() || name.empty() || name.front() == '.' ||
            name.find_first_of("/\\:") != std::string::npos ||
            libraryExtension(record.filename) != libraryExtension(source.filename) ||
            record.digest.size() != 64 || !names.insert(record.filename).second)
            throw std::runtime_error("Invalid library URL destination.");
        record.validators = safeValidators(std::move(record.validators));
        records.push_back(std::move(record));
    }
    return records;
}

void LibraryUrlCache::save(const std::vector<LibraryUrlSource>& records) const
{
    if (records.empty())
    {
        fs::remove(index);
        return;
    }
    std::ostringstream out;
    out << header;
    for (const auto& record : records)
        out << std::quoted(libraryPathUtf8(record.filename)) << ' ' << std::quoted(record.url)
            << ' ' << record.digest << ' ' << std::quoted(record.validators.etag)
            << ' ' << std::quoted(record.validators.lastModified) << '\n';
    if (!out || out.tellp() > static_cast<std::streamoff>(indexLimit))
        throw std::runtime_error("The library URL list is too large.");
    std::string error;
    if (!writeLibraryFile(index, out.str(), true, error))
        throw std::runtime_error("Cannot save the library URL list.");
}

void LibraryUrlCache::write(const fs::path& destination, const std::string& bytes, bool replace,
                            const DownloadedLibraryFile* download, LibraryWriteBatch* batch) const
{
    LibraryWriteBatch single;
    auto& writes = batch ? *batch : single;
    const auto next = writes.check(root, destination, bytes);
    std::string error;
    if (!download && !fs::exists(index))
    {
        if (!writeLibraryFile(destination, bytes, replace, error))
            throw std::runtime_error(error);
        writes.committed(next);
        return;
    }
    const SettingsWriteLock lock(index.parent_path());
#ifndef _WIN32
    if (download)
    {
        if (!fs::is_directory(fs::symlink_status(index.parent_path())))
            throw std::runtime_error("Invalid URL settings folder.");
        fs::permissions(index.parent_path(), fs::perms::owner_all);
    }
#endif
    const auto previous = sources();
    auto records = previous;
    const auto found = std::find_if(records.begin(), records.end(), [&](const auto& record) {
        const auto file = root / record.filename;
        std::error_code ignored;
        return destination.lexically_normal() == file || fs::equivalent(destination, file, ignored);
    });
    if (!download)
    {
        if (found != records.end())
            throw std::runtime_error("This file is linked to a URL. Use Save as or unlink it first.");
    }
    else
    {
        if (destination.parent_path() != root || libraryExtension(destination) != libraryExtension(download->path()) ||
            fs::is_symlink(fs::symlink_status(destination)))
            throw std::runtime_error("Invalid library URL destination.");
        LibraryUrlSource record{destination.filename(), download->url, fingerprint(bytes),
                                safeValidators(download->validators)};
        if (found == records.end())
            records.push_back(std::move(record));
        else
            *found = std::move(record);
        save(records);
    }
    if (!writeLibraryFile(destination, bytes, replace, error))
    {
        if (download) save(previous);
        throw std::runtime_error(error);
    }
    writes.committed(next);
}

bool LibraryUrlCache::refreshOne(const LibraryUrlSource& source, const LibraryFetch& fetch,
                                 const std::atomic<bool>& cancelled, LibraryWriteBatch& writes) const
{
    const auto file = root / source.filename;
    const auto url = parseLibraryUrl(source.url);
    const bool present = checkFile(file, source);
    auto response = fetch(url, present ? source.validators : LibraryValidators{});
    if (cancelled.load()) return false;
    if (response.notModified)
    {
        if (!present || (source.validators.etag.empty() && source.validators.lastModified.empty()))
            throw std::runtime_error("No cached response for this URL.");
        return false;
    }
    const auto digest = fingerprint(response.bytes);
    const bool changed = !present || digest != source.digest;
    if (changed) validateLibraryDownload(url, response.bytes);
    const auto validators = safeValidators(std::move(response.validators));
    if (!changed && validators == source.validators) return false;

    // Validator-only changes never publish a file or consume library space.
    if (changed) writes.check(root, file, response.bytes);
    if (cancelled.load()) return false;
    // Never hold the URL lock during HTTPS, parsing or a prompt. Check both
    // the link and the local file again before publishing a late response.
    const SettingsWriteLock lock(index.parent_path());
    auto records = sources();
    auto match = currentRecord(records, source);
    const bool replace = checkFile(file, source);
    if (!changed && !replace)
        throw std::runtime_error("The cached file was removed. Refresh again to download it.");
    if (cancelled.load()) return false;
    match->digest = digest;
    match->validators = validators;
    save(records);
    std::string error;
    if (changed && !writeLibraryFile(file, response.bytes, replace, error))
    {
        *match = source;
        save(records);
        throw std::runtime_error(error);
    }
    return changed;
}

LibraryRefreshResult LibraryUrlCache::refresh(const LibraryFetch& fetch, const std::atomic<bool>& cancelled) const
{
    LibraryRefreshResult result;
    LibraryWriteBatch writes;
    for (const auto& source : sources())
    {
        if (cancelled.load()) break;
        try
        {
            const auto changed = refreshOne(source, fetch, cancelled, writes);
            if (cancelled.load()) break;
            if (changed) ++result.updated;
            else ++result.unchanged;
        }
        catch (const std::exception& e)
        {
            if (cancelled.load()) break;
            if (result.failed == 0) result.firstError = libraryPathUtf8(source.filename) + " - " + e.what();
            ++result.failed;
        }
        writes.unlock(); // The next network request must run without the library lock.
    }
    return result;
}

void LibraryUrlCache::unlink(const LibraryUrlSource& source, bool deleteFile) const
{
    const SettingsWriteLock lock(index.parent_path());
    auto records = sources();
    records.erase(currentRecord(records, source));
    const auto file = root / source.filename;
    const bool remove = deleteFile && checkFile(file, source);
    save(records);
    if (remove)
    {
        std::error_code error;
        fs::remove(file, error);
        if (error)
        {
            records.push_back(source);
            save(records);
            throw std::runtime_error("Could not remove the cached file.");
        }
    }
}
}
