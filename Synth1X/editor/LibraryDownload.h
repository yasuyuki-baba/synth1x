#pragma once
#include <atomic>
#include <cstddef>
#include <string>
#include <utility>

namespace synth1x::editor::native
{
// The editor can only request cancellation while the library worker owns the
// response. Enforce the limit even without a trustworthy Content-Length.
struct LibraryDownload
{
    LibraryDownload(std::string address, std::size_t maximum)
        : url(std::move(address)), limit(maximum) {}

    const std::string url;
    const std::size_t limit;
    std::atomic<bool> cancelled{false};
    std::string bytes, error;

    bool append(const void* data, std::size_t size) noexcept
    {
        if (cancelled.load() || !error.empty()) return false;
        try {
            if (size > limit - bytes.size()) {
                error = "The download exceeds the file size limit.";
                return false;
            }
            if (size) bytes.append(static_cast<const char*>(data), size);
            return true;
        } catch (...) {
            cancelled.store(true);
            return false;
        }
    }
};

// Blocking, called only on the background library worker.
void downloadLibraryFile(LibraryDownload& request);
}
