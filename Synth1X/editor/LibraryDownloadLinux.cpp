#include "LibraryDownload.h"
#include <curl/curl.h>
#include <memory>

namespace synth1x::editor::native
{
namespace
{
std::size_t receive(char* data, std::size_t size, std::size_t count, void* context)
{
    const auto length = size * count;
    return static_cast<LibraryDownload*>(context)->append(data, length) ? length : 0;
}

int progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<LibraryDownload*>(context)->cancelled.load() ? 1 : 0;
}

std::string responseHeader(CURL* curl, const char* name)
{
    // Read only the final response, excluding redirects and proxy headers.
    curl_header* header = nullptr;
    if (curl_easy_header(curl, name, 0, CURLH_HEADER, -1, &header) != CURLHE_OK ||
        header->amount != 1) return {};
    return header->value;
}
}

void downloadLibraryFile(LibraryDownload& request)
{
    if (request.cancelled.load()) return;
    // Balance the process-wide reference without disturbing the host's own
    // clients. libcurl 7.84 introduced thread-safe global init on Linux.
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        request.error = "Could not initialize HTTPS.";
        return;
    }
    struct Cleanup { ~Cleanup() { curl_global_cleanup(); } } cleanup;
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
    auto addHeader = [&](const char* name, const std::string& value) {
        if (value.empty()) return true;
        auto* list = curl_slist_append(headers.get(), (name + value).c_str());
        if (!list) return false;
        if (!headers) headers.reset(list);
        return true;
    };
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    auto* curl = handle.get();
    if (!curl ||
        !addHeader("If-None-Match: ", request.ifNoneMatch) ||
        !addHeader("If-Modified-Since: ", request.ifModifiedSince) ||
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get()) ||
        curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str()) ||
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https") ||
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https") ||
#else
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, long(CURLPROTO_HTTPS)) ||
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, long(CURLPROTO_HTTPS)) ||
#endif
        curl_easy_setopt(curl, CURLOPT_DISALLOW_USERNAME_IN_URL, 1L) ||
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L) ||
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L) ||
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) ||
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L) ||
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 90L) ||
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L) ||
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L) ||
        curl_easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(request.limit)) ||
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive) ||
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &request) ||
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L) ||
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress) ||
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &request)) {
        request.error = "Could not configure the HTTPS download.";
        return;
    }

    const auto result = curl_easy_perform(curl);
    if (request.cancelled.load() || !request.error.empty()) return;
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (result == CURLE_FILESIZE_EXCEEDED)
        request.error = "The download exceeds the file size limit.";
    else if (result == CURLE_OPERATION_TIMEDOUT)
        request.error = "The download timed out.";
    else if (result != CURLE_OK)
        request.error = "The HTTPS download failed.";
    else if (status == 304 && request.conditional())
        request.notModified = true;
    else if (status == 200) {
        request.etag = responseHeader(curl, "ETag");
        request.lastModified = responseHeader(curl, "Last-Modified");
    } else
        request.error = "The server did not return the requested file.";
}
}
