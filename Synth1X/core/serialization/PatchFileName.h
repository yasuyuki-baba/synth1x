#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace synth1x
{
inline constexpr char presetExtension[] = ".sy1x.xml";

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
