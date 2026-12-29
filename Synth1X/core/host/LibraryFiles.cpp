#include "LibraryFiles.h"
#include <archive_blake2.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <stdio.h>
#endif

namespace synth1x::host
{
namespace fs = std::filesystem;

LibraryDigest libraryDigest(std::string_view bytes)
{
    LibraryDigest digest;
    static_assert(digest.size() == BLAKE2S_OUTBYTES);
    if (blake2s(digest.data(), digest.size(), bytes.data(), bytes.size(), nullptr, 0) != 0)
        throw std::runtime_error("Cannot fingerprint the library file.");
    return digest;
}

std::string libraryPathUtf8(const fs::path& path)
{
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

// A sibling temporary is renamed only after a complete write. Never truncate the
// existing destination. Exclusive temporary creation avoids sharing instances.
bool writeLibraryFile(const fs::path &destination, const std::string &bytes, bool replace, std::string &error)
{
    fs::path staging;
    try
    {
        fs::create_directories(destination.parent_path());
        static std::atomic<unsigned> serial{};
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            staging = destination.parent_path() /
                      (libraryWritePrefix +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                       std::to_string(serial++));
            if (fs::create_directory(staging))
                break;
            staging.clear();
        }
        if (staging.empty())
            throw std::runtime_error("Cannot create temporary directory.");
        auto temporary = staging / "data";
        {
            std::ofstream out(temporary, std::ios::binary);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            out.flush();
            if (!out)
                throw std::runtime_error("Cannot write the complete preset file.");
            out.close();
            if (!out)
                throw std::runtime_error("Cannot close the preset file.");
        }
#ifdef _WIN32
        const auto flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), flags))
            throw std::runtime_error("Cannot publish the destination file.");
#elif defined(__APPLE__)
        if (renamex_np(temporary.c_str(), destination.c_str(), replace ? 0 : RENAME_EXCL) != 0)
            throw std::runtime_error("Cannot publish the destination file.");
#else
        if (!replace)
        {
            // Publish without overwriting a concurrently created destination.
            fs::create_hard_link(temporary, destination);
        }
        else
            fs::rename(temporary, destination);
#endif
        std::error_code cleanupError;
        fs::remove_all(staging, cleanupError);
        error.clear();
        return true;
    }
    catch (const std::exception &e)
    {
        error = e.what();
        if (!staging.empty())
        {
            std::error_code ignored;
            fs::remove_all(staging, ignored);
        }
        return false;
    }
}

std::string readLibraryFile(const fs::path &path, std::uintmax_t maximumBytes)
{
    auto size = fs::file_size(path);
    if (size > maximumBytes)
        throw std::runtime_error("File exceeds the size limit.");
    std::ifstream in(path, std::ios::binary);
    std::string s(static_cast<std::size_t>(size), '\0');
    if (!in.read(s.data(), s.size()) || in.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Cannot read the complete file.");
    return s;
}

} // namespace synth1x::host
