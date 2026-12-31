#pragma once
#include "serialization/PatchFileName.h"
#include <algorithm>
#include <string>
#include <string_view>

namespace synth1x::editor
{
inline constexpr std::size_t maxPresetNameBytes = 255 - std::string_view(presetExtension).size();

inline bool presetFileCharacter(unsigned char c)
{
    return c >= 32 && c != 127 && std::string_view("/\\:*?\"<>|").find(c) == std::string_view::npos;
}

// Some file pickers leave .xml outside the selected text. Pasting a full
// filename can then yield Pad.sy1x.xml.xml or Pad.sy1.xml.
inline std::string_view presetNameStem(std::string_view name)
{
    auto suffix = libraryFileExtension(name);
    if (suffix == ".xml")
    {
        name.remove_suffix(suffix.size());
        suffix = libraryFileExtension(name);
    }
    if (suffix == ".sy1" || isXmlPatchExtension(suffix))
        name.remove_suffix(suffix.size());
    return name;
}

inline std::string presetSaveFilename(const std::string& name)
{
    const auto stem = presetNameStem(name);
    if (stem.find_first_not_of(' ') == stem.npos || stem.size() > maxPresetNameBytes) return {};
    if (libraryFileExtension(name) == presetExtension) return name;
    return std::string(stem) + presetExtension;
}

// Both Save as and Export suggest a single filename, even for imported titles.
inline std::string suggestedPresetName(std::string title)
{
    title.resize(presetNameStem(title).size());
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
    name.resize(presetNameStem(name).size());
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
