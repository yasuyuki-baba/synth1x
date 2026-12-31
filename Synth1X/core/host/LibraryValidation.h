#pragma once
#include "PatchLibrary.h"
#include "ProcessorBridge.h"
#include "patch/PatchFormat.h"
#include <optional>
#include <stdexcept>
#include <string>

namespace synth1x::host
{
// Loading a legacy sound can succeed even when an opaque header cannot
// survive the catalog's conversion to resolved dials. Check both steps
// before replacing an existing file and when classifying each library row.
inline std::optional<ContinuousPatch> resolveLibraryPatch(ProcessorBridge& scratch,
                                                         const std::string& text, std::string& error)
{
    if (!scratch.loadPatch(text, error))
        return std::nullopt;
    if (scratch.currentPatchName().size() > PatchLibrary::maximumNameBytes)
    {
        error = "The patch name exceeds the library name limit.";
        return std::nullopt;
    }
    try
    {
        return parseContinuousPatch(scratch.savePatch());
    }
    catch (const std::runtime_error& e)
    {
        error = e.what();
        return std::nullopt;
    }
}
}
