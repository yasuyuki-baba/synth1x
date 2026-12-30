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
    LibraryDownload(std::string address, std::size_t maximum, std::atomic<bool>& stop)
        : url(std::move(address)), limit(maximum), cancelled(stop) {}

    const std::string url;
    const std::size_t limit;
    std::atomic<bool>& cancelled;
    std::string bytes, error;
    std::string ifNoneMatch, ifModifiedSince;
    std::string etag, lastModified;
    bool notModified = false;

    bool conditional() const { return !ifNoneMatch.empty() || !ifModifiedSince.empty(); }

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
