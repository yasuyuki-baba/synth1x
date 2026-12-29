#include "LibraryDownload.h"
#include <chrono>
#include <memory>
#include <windows.h>
#include <winhttp.h>

namespace synth1x::editor::native
{
namespace
{
using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;

bool addCondition(HINTERNET file, const wchar_t* field, const std::string& value)
{
    if (value.empty()) return true;
    std::wstring header(field);
    header.append(value.begin(), value.end());
    return WinHttpAddRequestHeaders(file, header.c_str(), static_cast<DWORD>(header.size()), WINHTTP_ADDREQ_FLAG_ADD);
}

std::string responseHeader(HINTERNET file, DWORD field)
{
    wchar_t value[4097];
    DWORD size = sizeof(value);
    if (!WinHttpQueryHeaders(file, field, nullptr, value, &size, nullptr)) return {};
    std::string result;
    for (DWORD i = 0; i < size / sizeof(wchar_t); ++i) {
        if (value[i] < 32 || value[i] > 126) return {};
        result += static_cast<char>(value[i]);
    }
    return result;
}

// Only one WinHTTP operation is pending at a time. Keep the worker interruptible
// even during DNS, TLS negotiation or a stalled read.
struct Transfer
{
    HttpHandle session{WinHttpOpen(L"Synth1X", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   nullptr, nullptr, WINHTTP_FLAG_ASYNC), WinHttpCloseHandle};
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE drained = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool notify = session && done && drained &&
        WinHttpSetOption(session.get(), WINHTTP_OPTION_UNLOAD_NOTIFY_EVENT, &drained, sizeof(drained));
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    DWORD asyncError = 0, received = 0;
    char buffer[32768];

    ~Transfer()
    {
        // Drain callbacks before releasing the buffer or unloading the plugin.
        session.reset();
        if (notify) WaitForSingleObject(drained, INFINITE);
        if (done) CloseHandle(done);
        if (drained) CloseHandle(drained);
    }

    static void CALLBACK complete(HINTERNET, DWORD_PTR context, DWORD status, void* info, DWORD length)
    {
        auto& transfer = *reinterpret_cast<Transfer*>(context);
        if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
            transfer.asyncError = static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError;
        transfer.received = length;
        SetEvent(transfer.done);
    }

    bool wait(BOOL started, LibraryDownload& request)
    {
        DWORD error = started ? ERROR_SUCCESS : GetLastError();
        while (started && !request.cancelled.load()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                request.error = "The download timed out.";
                return false;
            }
            const DWORD result = WaitForSingleObject(done, 100);
            if (result == WAIT_TIMEOUT) continue;
            if (result == WAIT_OBJECT_0) {
                error = asyncError;
                if (!error) return true;
            }
            break;
        }
        if (!request.cancelled.load())
            request.error = error == ERROR_WINHTTP_TIMEOUT ? "The download timed out." : "The HTTPS download failed.";
        return false;
    }
};
}

void downloadLibraryFile(LibraryDownload& request)
{
    if (request.cancelled.load()) return;
    const std::wstring url(request.url.begin(), request.url.end());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, ICU_REJECT_USERPWD, &parts) ||
        parts.nScheme != INTERNET_SCHEME_HTTPS || !parts.dwHostNameLength) {
        request.error = "Enter a direct HTTPS link without credentials.";
        return;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring target(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength) target.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    Transfer transfer;
    if (!transfer.notify || !WinHttpSetTimeouts(transfer.session.get(), 10000, 10000, 15000, 15000)) {
        request.error = "The HTTPS session failed.";
        return;
    }
    HttpHandle connection(WinHttpConnect(transfer.session.get(), host.c_str(), parts.nPort, 0), WinHttpCloseHandle);
    HttpHandle file(connection ? WinHttpOpenRequest(connection.get(), L"GET", target.c_str(),
        nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr, WinHttpCloseHandle);
    DWORD disabled = WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_COOKIES;
    DWORD redirects = 5, policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    BOOL rejectCredentials = TRUE;
    if (!file ||
        !addCondition(file.get(), L"If-None-Match: ", request.ifNoneMatch) ||
        !addCondition(file.get(), L"If-Modified-Since: ", request.ifModifiedSince) ||
        !WinHttpSetOption(file.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSetOption(file.get(), WINHTTP_OPTION_REJECT_USERPWD_IN_URL, &rejectCredentials, sizeof(rejectCredentials)) ||
        !WinHttpSetOption(file.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) ||
        !WinHttpSetOption(file.get(), WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &redirects, sizeof(redirects)) ||
        WinHttpSetStatusCallback(file.get(), Transfer::complete, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS, 0)
            == WINHTTP_INVALID_STATUS_CALLBACK) {
        request.error = "The HTTPS request could not be prepared.";
        return;
    }
    if (!transfer.wait(WinHttpSendRequest(file.get(), nullptr, 0, nullptr, 0, 0,
                                         reinterpret_cast<DWORD_PTR>(&transfer)), request) ||
        !transfer.wait(WinHttpReceiveResponse(file.get(), nullptr), request)) return;

    DWORD status = 0, size = sizeof(status);
    const bool receivedStatus = WinHttpQueryHeaders(file.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                                   nullptr, &status, &size, nullptr);
    if (receivedStatus && status == 304 && request.conditional()) {
        request.notModified = true;
        return;
    }
    if (!receivedStatus || status != 200) {
        request.error = "The server did not return the requested file.";
        return;
    }
    request.etag = responseHeader(file.get(), WINHTTP_QUERY_ETAG);
    request.lastModified = responseHeader(file.get(), WINHTTP_QUERY_LAST_MODIFIED);
    ULONGLONG length = 0;
    size = sizeof(length);
    const bool known = WinHttpQueryHeaders(file.get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                                           nullptr, &length, &size, nullptr);
    if (known && length > request.limit) {
        request.error = "The download exceeds the file size limit.";
        return;
    }
    while (!request.cancelled.load()) {
        if (!transfer.wait(WinHttpReadData(file.get(), transfer.buffer, sizeof(transfer.buffer), nullptr), request)) return;
        if (!transfer.received) {
            if (known && request.bytes.size() != length) request.error = "The download was incomplete.";
            return;
        }
        if (!request.append(transfer.buffer, transfer.received)) return;
    }
}
}
