#pragma once
#include "LibraryUrl.h"
#include <atomic>
#include <functional>
#include <vector>

namespace synth1x::host
{
class LibraryWriteBatch;
struct LibraryUrlSource
{
    std::filesystem::path filename;
    std::string url, digest;
    LibraryValidators validators;

    bool operator==(const LibraryUrlSource&) const = default;
};

struct LibraryUrlResponse
{
    std::string bytes;
    LibraryValidators validators;
    bool notModified = false;
};
using LibraryFetch = std::function<LibraryUrlResponse(const LibraryUrl&, const LibraryValidators&)>;

struct LibraryRefreshResult
{
    std::size_t updated = 0, unchanged = 0, failed = 0;
    std::string firstError;
};

// Only user settings can authorize a network request. The library contains
// ordinary files whose relative paths are also their stable catalog identities.
class LibraryUrlCache
{
public:
    LibraryUrlCache(const std::filesystem::path& library, const std::filesystem::path& settings = {});
    // Only a bookmark resolved by the OS can authorize moving a URL list.
    void restoreMovedLibrary(const std::filesystem::path& bookmarkedRoot) const;
    std::vector<LibraryUrlSource> sources() const;
    void write(const std::filesystem::path& destination, const std::string& bytes,
               bool replace, const DownloadedLibraryFile* download = nullptr,
               LibraryWriteBatch* batch = nullptr) const;
    LibraryRefreshResult refresh(const LibraryFetch& fetch, const std::atomic<bool>& cancelled) const;
    void unlink(const LibraryUrlSource& source, bool deleteFile) const;

private:
    void save(const std::vector<LibraryUrlSource>& records) const;
    bool refreshOne(const LibraryUrlSource& source, const LibraryFetch& fetch,
                    const std::atomic<bool>& cancelled, LibraryWriteBatch& writes) const;

    std::filesystem::path root, index;
};
}
