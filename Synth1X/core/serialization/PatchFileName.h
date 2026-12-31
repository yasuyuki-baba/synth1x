#pragma once

#include <algorithm>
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

inline bool reservedLibraryName(std::string_view name)
{
    // Keep the same filename on all platforms, including Windows device names.
    std::string stem(name.substr(0, name.find('.')));
    for (auto& c : stem)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    stem.erase(stem.find_last_not_of(' ') + 1);
    if (stem.starts_with("com") || stem.starts_with("lpt"))
    {
        // Windows also recognizes superscript 1, 2 and 3. Compare their UTF-8 bytes.
        const auto number = std::string_view(stem).substr(3);
        return (number.size() == 1 && number[0] >= '0' && number[0] <= '9') ||
               number == "\xc2\xb9" || number == "\xc2\xb2" || number == "\xc2\xb3";
    }
    return stem == "con" || stem == "aux" || stem == "prn" || stem == "nul" ||
           stem == "conin$" || stem == "conout$";
}

// Apply to each new path component. A preset stem also needs room for its suffix.
inline bool validLibraryName(std::string_view name, std::size_t maxBytes = 255)
{
    return !name.empty() && name.size() <= maxBytes &&
           name.front() != '.' && name.front() != ' ' && name.back() != '.' && name.back() != ' ' &&
           std::all_of(name.begin(), name.end(), presetFileCharacter) && !reservedLibraryName(name);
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
