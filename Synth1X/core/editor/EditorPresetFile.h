#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace synth1x::editor
{
inline constexpr char presetExtension[] = ".sy1x";
inline constexpr std::size_t maxPresetNameBytes = 255 - std::string_view(presetExtension).size();

inline bool presetFileCharacter(unsigned char c)
{
    return c >= 32 && c != 127 && std::string_view("/\\:*?\"<>|").find(c) == std::string_view::npos;
}

inline void stripPresetExtension(std::string& name)
{
    const auto dot = name.rfind('.');
    if (dot == std::string::npos) return;
    auto suffix = name.substr(dot);
    for (char& c : suffix)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (suffix == ".sy1" || suffix == presetExtension)
        name.resize(dot);
}

// Both Save as and Export suggest a single filename, even for imported titles.
inline std::string suggestedPresetName(std::string title)
{
    stripPresetExtension(title);
    for (auto& c : title)
        if (!presetFileCharacter(c)) c = '_';
    if (title.size() > maxPresetNameBytes || title.find_first_not_of(' ') == std::string::npos) return "Untitled";
    if (title.front() == '.') title.front() = '_';
    return title;
}

// Libraries can contain nested banks such as Live/Pads.
inline std::string libraryPresetPath(std::string name, std::string_view folder)
{
    const auto valid = [](std::string_view part) {
        return !part.empty() && part.front() != '.' && part.find_first_not_of(' ') != std::string_view::npos &&
               part.size() <= 255 &&
               std::all_of(part.begin(), part.end(), presetFileCharacter);
    };
    stripPresetExtension(name);
    if (!valid(name) || name.size() > maxPresetNameBytes) return {};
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
    return path + name + presetExtension;
}
}
