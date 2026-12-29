#pragma once
#include <algorithm>
#include <string>
#include <string_view>

namespace synth1x::editor
{
// Files supplies the location for Export. Save as accepts only a path
// inside the library, with an optional folder such as "Live/Pads".
inline bool mobileFileCharacter(unsigned char c)
{
    return c >= 32 && c != 127 && std::string_view("/\\:*?\"<>|").find(c) == std::string_view::npos;
}

inline void stripPresetExtension(std::string& name)
{
    if (name.ends_with(".sy1") || name.ends_with(".SY1") ||
        name.ends_with(".Sy1") || name.ends_with(".sY1"))
        name.resize(name.size() - 4);
}

inline std::string mobilePresetName(std::string title)
{
    stripPresetExtension(title);
    for (auto& c : title)
        if (!mobileFileCharacter(c)) c = '_';
    if (title.empty() || title.size() > 251) return "Untitled";
    if (title.front() == '.') title.front() = '_';
    return title;
}

inline std::string mobilePresetPath(std::string name, std::string_view folder)
{
    const auto valid = [](std::string_view part) {
        return !part.empty() && part.front() != '.' && part.find_first_not_of(' ') != std::string_view::npos &&
               part.size() <= 255 &&
               std::all_of(part.begin(), part.end(), mobileFileCharacter);
    };
    stripPresetExtension(name);
    if (!valid(name) || name.size() > 251) return {};
    std::string path;
    while (!folder.empty())
    {
        const auto separator = folder.find('/');
        const auto part = folder.substr(0, separator);
        if (!valid(part)) return {};
        path.append(part).append("/");
        if (separator == std::string_view::npos) break;
        folder.remove_prefix(separator + 1);
    }
    return path + name + ".sy1";
}
}
