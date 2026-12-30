#pragma once
#include <cstddef>
#include <filesystem>
#include <string>

namespace synth1x::host
{
struct LibraryUrl
{
    std::string url;
    std::filesystem::path filename;
    std::size_t limit;
};

// Use the original path for the local name. Keep query strings out of the local filename.
LibraryUrl parseLibraryUrl(const std::string& text);

struct LibraryValidators
{
    std::string etag, lastModified;
    bool operator==(const LibraryValidators&) const = default;
};

void validateLibraryDownload(const LibraryUrl& source, std::string bytes);

// Keep the validated file alive through ordinary catalog registration, including
// any conflict prompt. The downloaded bytes never become a library path directly.
class DownloadedLibraryFile
{
public:
    DownloadedLibraryFile(const LibraryUrl& source, std::string bytes, LibraryValidators headers = {});
    ~DownloadedLibraryFile();
    DownloadedLibraryFile(const DownloadedLibraryFile&) = delete;
    DownloadedLibraryFile& operator=(const DownloadedLibraryFile&) = delete;
    const std::filesystem::path& path() const { return file; }

    const std::string url;
    const LibraryValidators validators;

private:
    std::filesystem::path file;
};
}
