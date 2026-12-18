#pragma once
#include "PatchLibrary.h"

namespace synth1x::host
{
// Both the source and its title can expand to six bytes per character
// (&quot;) in XML. Allow separate space for controls and framing.
inline constexpr std::size_t maximumProcessorBytes = 12 * PatchLibrary::maximumPatchBytes + 64 * 1024;
inline constexpr std::size_t maximumBrowserBytes = 32 * 1024 * 1024;
inline constexpr std::size_t maximumSoundBytes = 16 + maximumProcessorBytes + maximumBrowserBytes;
inline constexpr std::size_t maximumSessionBytes = 2 * maximumSoundBytes + 8;
}
