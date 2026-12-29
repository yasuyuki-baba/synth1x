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

// Use the original path for the local name. Query strings are for the request only.
LibraryUrl parseLibraryUrl(const std::string& text);

// Keep the validated file alive through ordinary catalog registration, including
// any conflict prompt. The downloaded bytes never become a library path directly.
class DownloadedLibraryFile
{
public:
    DownloadedLibraryFile(const LibraryUrl& source, std::string bytes);
    ~DownloadedLibraryFile();
    DownloadedLibraryFile(const DownloadedLibraryFile&) = delete;
    DownloadedLibraryFile& operator=(const DownloadedLibraryFile&) = delete;
    const std::filesystem::path& path() const { return file; }

private:
    std::filesystem::path file;
};
}
