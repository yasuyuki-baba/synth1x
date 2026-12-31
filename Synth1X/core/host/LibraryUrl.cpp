#include "LibraryUrl.h"
#include "LibraryFiles.h"
#include "PatchLibrary.h"
#include "ProcessorBridge.h"
#include "patch/PatchFormat.h"
#include "patch/PatchLoader.h"
#include <charconv>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace synth1x::host
{
namespace fs = std::filesystem;
namespace
{
std::string lowerAscii(std::string value)
{
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
    return value;
}

bool validAuthority(std::string_view authority)
{
    // Accept ASCII host names and bracketed IPv6 addresses, never user info.
    if (authority.starts_with('['))
    {
        const auto end = authority.find(']');
        if (end == std::string_view::npos || authority.find(':') >= end ||
            authority.substr(1, end - 1).find_first_not_of("0123456789abcdefABCDEF:.") != std::string_view::npos)
            return false;
        authority.remove_prefix(end + 1);
    }
    else
    {
        constexpr auto allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.";
        const auto host = authority.substr(0, authority.find(':'));
        if (host.empty() || host.front() == '.' || host.find_first_not_of(allowed) != std::string_view::npos)
            return false;
        authority.remove_prefix(host.size());
    }
    if (authority.empty())
        return true;
    if (!authority.starts_with(':'))
        return false;
    unsigned port = 0;
    const auto last = authority.data() + authority.size();
    const auto parsed = std::from_chars(authority.data() + 1, last, port);
    return parsed.ec == std::errc{} && parsed.ptr == last && port > 0 && port <= 65535;
}

bool reservedName(const std::string& name)
{
    // Keep the same filename on all platforms, including Windows device names.
    auto stem = lowerAscii(name.substr(0, name.find('.')));
    stem.erase(stem.find_last_not_of(' ') + 1);
    return stem == "con" || stem == "aux" || stem == "prn" || stem == "nul" ||
           stem == "conin$" || stem == "conout$" ||
           ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 &&
            stem[3] >= '0' && stem[3] <= '9');
}

bool containsSound(const PatchLibrary& bank)
{
    ProcessorBridge scratch;
    std::string error;
    for (const auto& patch : bank.patches())
    {
        if (!patch.error.empty() || !scratch.loadPatch(patch.text, error) ||
            scratch.currentPatchName().size() > PatchLibrary::maximumNameBytes)
            continue;
        // Legacy patches can consist of a title alone. A download needs more
        // evidence so a login page or a one-line server error cannot replace a bank.
        if (isXmlPatch(patch.text) || isContinuousPatch(patch.text))
            return true;
        const auto document = parsePatchDocument(patch.text);
        if (document.version() || !document.entries.empty())
            return true;
    }
    return false;
}
}

LibraryUrl parseLibraryUrl(const std::string& text)
{
    constexpr std::string_view prefix = "https://";
    const auto path = text.find('/', prefix.size());
    if (text.size() > 8192 || lowerAscii(text.substr(0, prefix.size())) != prefix ||
        path == std::string::npos || !validAuthority(std::string_view(text).substr(prefix.size(), path - prefix.size())))
        throw std::runtime_error("Enter a direct HTTPS link without a username or password.");

    const auto end = text.find_first_of("?#", path);
    const auto start = text.rfind('/', end) + 1;
    std::string name, url = "https://" + text.substr(prefix.size(), path - prefix.size());
    for (auto i = path; i < text.size() && text[i] != '#'; ++i)
    {
        auto c = static_cast<unsigned char>(text[i]);
        if (c <= ' ' || c == 127 || c == '\\')
            throw std::runtime_error("The link contains invalid characters.");
        if (c == '%')
        {
            if (i + 2 >= text.size())
                throw std::runtime_error("Invalid URL escape.");
            const auto* digits = text.data() + i + 1;
            const auto decoded = std::from_chars(digits, digits + 2, c, 16);
            if (decoded.ec != std::errc{} || decoded.ptr != digits + 2 || c < 32 || c == 127)
                throw std::runtime_error("Invalid URL escape.");
            url.append(text, i, 3);
            i += 2;
        }
        else if (c >= 128)
        {
            constexpr char hex[] = "0123456789ABCDEF";
            url += '%';
            url += hex[c >> 4];
            url += hex[c & 15];
        }
        else
            url += static_cast<char>(c);
        if (i >= start && i < end)
            name += static_cast<char>(c);
    }
    if (url.size() > 8192)
        throw std::runtime_error("The encoded URL is too long.");
    if (name.empty() || name.size() > 255 || name.front() == '.' || name.front() == ' ' ||
        name.find_first_of("/\\:*?\"<>|") != std::string::npos || reservedName(name))
        throw std::runtime_error("The link needs a valid file name.");
    fs::path filename;
    try
    {
        filename = fs::path(std::u8string(name.begin(), name.end()));
        // POSIX paths also accept arbitrary bytes. Validate UTF-8 before showing the name.
        (void)filename.u32string();
    }
    catch (const std::exception&)
    {
        throw std::runtime_error("The link needs a UTF-8 file name.");
    }
    const auto kind = libraryFileKind(filename);
    if (kind == LibraryFileKind::unsupported)
        throw std::runtime_error("Use a direct link to a .sy1, .sy1x.xml, .sy1x, .zip, .rar or .7z file.");
    return {std::move(url), filename, kind == LibraryFileKind::patch ? PatchLibrary::maximumPatchBytes
                                                                    : PatchLibrary::maximumBankBytes};
}

void validateLibraryDownload(const LibraryUrl& source, std::string bytes)
{
    if (bytes.empty() || bytes.size() > source.limit || source.filename != source.filename.filename() ||
        libraryFileKind(source.filename) == LibraryFileKind::unsupported)
        throw std::runtime_error("Invalid download or file size.");
    PatchLibrary bank;
    std::string error;
    if (!bank.openSource(source.filename, std::move(bytes), error) || !containsSound(bank))
        throw std::runtime_error("The download contains no readable Synth1 sounds.");
}

DownloadedLibraryFile::DownloadedLibraryFile(const LibraryUrl& source, std::string bytes, LibraryValidators headers)
    : url(source.url), validators(std::move(headers))
{
    if (parseLibraryUrl(url).filename != source.filename || bytes.empty() || bytes.size() > source.limit)
        throw std::runtime_error("Invalid download or file size.");
    const auto temp = fs::temp_directory_path();
    std::random_device random;
    for (unsigned attempt = 0; attempt < 8; ++attempt)
    {
        const auto directory = temp / ("synth1x-download-" + std::to_string(random()));
        file = directory / source.filename;
        if (!fs::create_directory(directory))
            continue;
        try
        {
#ifndef _WIN32
            fs::permissions(directory, fs::perms::owner_all);
#endif
            std::string error;
            if (!writeLibraryFile(file, bytes, false, error))
                throw std::runtime_error("Could not save the downloaded file.");
            validateLibraryDownload(source, std::move(bytes));
            return;
        }
        catch (...)
        {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
            throw;
        }
    }
    throw std::runtime_error("Could not create a temporary download folder.");
}

DownloadedLibraryFile::~DownloadedLibraryFile()
{
    std::error_code ignored;
    fs::remove_all(file.parent_path(), ignored);
}
}
