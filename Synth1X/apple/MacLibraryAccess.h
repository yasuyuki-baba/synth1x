#pragma once

#include <filesystem>
#include <memory>
#include <string>

namespace synth1x::host
{
// A macOS AUv3 instance needs access even when its editor is closed (MIDI programs).
class MacLibraryAccess
{
public:
    MacLibraryAccess();
    ~MacLibraryAccess();
    std::filesystem::path restore();
    bool choose(std::filesystem::path& directory, std::string& error);
    const std::string& error() const { return restoreError; }

private:
    class Scope;
    std::unique_ptr<Scope> active;
    std::string restoreError;
};
}
