#pragma once
#include "PatchMetadata.h"
#include <array>
#include <string>
#include <string_view>

namespace synth1x
{
inline constexpr int currentPatchFormatVersion = 200;
// Values use host dial units, not normalized values. p126 belongs to the
// legacy host ABI; the file version is carried by the header instead.
struct ContinuousPatch
{
    std::string name;
    std::vector<std::string> metadata;
    std::array<float,129> values{};
};
bool isContinuousPatch(std::string_view text);
ContinuousPatch parseContinuousPatch(std::string_view text);
std::string formatContinuousPatch(const ContinuousPatch& patch);
// XML files carry the same resolved dials as the line-based state codec.
// Detection includes malformed XML so it cannot become a legacy preset title.
bool isXmlPatch(std::string_view text);
ContinuousPatch parseXmlPatch(std::string_view text);
std::string formatXmlPatch(const ContinuousPatch& patch);
// Keep the saved format and dials, independent of any edits in the processor.
std::string renamePatchTitle(std::string_view original, const std::string& newName);
}
