#pragma once
#include <array>
#include <string_view>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <string>

namespace synth1x::host
{
// Limits apply to decoded patch text, including every member of a bank.
struct LibrarySize
{
    static constexpr std::size_t maximumPatches = 100000;
    static constexpr std::size_t maximumBytes = 512u * 1024u * 1024u;
    std::size_t count = 0, bytes = 0;

    template<class Patches>
    static LibrarySize bank(const Patches& patches)
    {
        LibrarySize size{patches.size(), 0};
        for (const auto& patch : patches)
            size.bytes += patch.text.size();
        return size;
    }

    bool include(LibrarySize source)
    {
        if (count > maximumPatches || bytes > maximumBytes ||
            source.count > maximumPatches - count || source.bytes > maximumBytes - bytes)
            return false;
        count += source.count;
        bytes += source.bytes;
        return true;
    }

    // An older library may need several replacements to fit. Each step must
    // reduce at least one excess without creating or increasing another.
    bool allowsWrite(LibrarySize next) const
    {
        if (next.count <= maximumPatches && next.bytes <= maximumBytes)
            return true;
        if ((next.count > maximumPatches && next.count > count) ||
            (next.bytes > maximumBytes && next.bytes > bytes))
            return false;
        return (count > maximumPatches && next.count < count) ||
               (bytes > maximumBytes && next.bytes < bytes);
    }
};

inline constexpr char libraryWritePrefix[] = ".patch-write-";
using LibraryDigest = std::array<char, 32>;
LibraryDigest libraryDigest(std::string_view bytes);
std::string libraryPathUtf8(const std::filesystem::path& path);
std::string readLibraryFile(const std::filesystem::path& path, std::uintmax_t maximumBytes);
std::filesystem::path createLibraryStagingDirectory(const std::filesystem::path& destination);
bool writeLibraryFile(const std::filesystem::path& destination, const std::string& bytes,
                      bool replace, std::string& error);

enum class LibraryFileKind
{
    unsupported,
    patch,
    zip,
    rar,
    sevenZip
};

inline std::string libraryExtension(const std::filesystem::path& path)
{
    const auto bytes = path.extension().u8string();
    std::string extension(bytes.begin(), bytes.end());
    for(auto& c : extension)
        if(static_cast<unsigned char>(c) < 128)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return extension;
}

inline bool isXmlPatchFile(const std::filesystem::path& path)
{
    return libraryExtension(path) == ".sy1x";
}

inline LibraryFileKind libraryFileKind(const std::filesystem::path& path)
{
    const auto extension = libraryExtension(path);
    if(extension == ".sy1" || extension == ".sy1x") return LibraryFileKind::patch;
    if(extension == ".zip") return LibraryFileKind::zip;
    if(extension == ".rar") return LibraryFileKind::rar;
    if(extension == ".7z") return LibraryFileKind::sevenZip;
    return LibraryFileKind::unsupported;
}

inline bool isLibraryArchive(LibraryFileKind kind)
{
    return kind == LibraryFileKind::zip || kind == LibraryFileKind::rar ||
           kind == LibraryFileKind::sevenZip;
}

// Preserve case-insensitive natural path ordering across loose and archived
// sounds, including stable ties between differently padded numeric names.
inline bool naturalLibraryPathLess(const std::string &a, const std::string &b)
{
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size())
    {
        if (std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j])))
        {
            auto x = i, y = j;
            while (i < a.size() && std::isdigit(static_cast<unsigned char>(a[i])))
                ++i;
            while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j])))
                ++j;
            while (x + 1 < i && a[x] == '0')
                ++x;
            while (y + 1 < j && b[y] == '0')
                ++y;
            if (i - x != j - y)
                return i - x < j - y;
            int n = a.compare(x, i - x, b, y, j - y);
            if (n)
                return n < 0;
        }
        else
        {
            auto x = std::tolower(static_cast<unsigned char>(a[i++])),
                 y = std::tolower(static_cast<unsigned char>(b[j++]));
            if (x != y)
                return x < y;
        }
    }
    return i == a.size() && j != b.size();
}
}
