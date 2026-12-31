#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace synth1x
{
inline constexpr char presetExtension[] = ".sy1x.xml";

inline bool presetFileCharacter(unsigned char c)
{
    return c >= 32 && c != 127 && std::string_view("/\\:*?\"<>|").find(c) == std::string_view::npos;
}

inline bool reservedLibraryName(const std::string& name)
{
    // Keep the same filename on all platforms, including Windows device names.
    auto stem = name.substr(0, name.find('.'));
    for (auto& c : stem)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    stem.erase(stem.find_last_not_of(' ') + 1);
    return stem == "con" || stem == "aux" || stem == "prn" || stem == "nul" ||
           stem == "conin$" || stem == "conout$" ||
           ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 &&
            stem[3] >= '0' && stem[3] <= '9');
}

// Disk files, archive entries and picker names share one suffix rule. Plain
// .xml files (including settings and palettes) are never library patches.
inline std::string libraryFileExtension(std::string_view name)
{
    const auto dot = name.find_last_of("./\\");
    if (dot == name.npos || name[dot] != '.') return {};
    auto lower = [](std::string_view suffix) {
        std::string result(suffix);
        for (auto& c : result)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return result;
    };
    auto extension = lower(name.substr(dot));
    constexpr auto length = std::string_view(presetExtension).size();
    if (extension == ".xml" && name.size() >= length && lower(name.substr(name.size() - length)) == presetExtension)
        return presetExtension;
    return extension;
}

inline bool isXmlPatchExtension(std::string_view extension)
{
    return extension == presetExtension || extension == ".sy1x";
}
}
