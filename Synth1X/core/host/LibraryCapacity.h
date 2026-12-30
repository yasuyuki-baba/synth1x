#pragma once
#include "LibraryFiles.h"
#include "SettingsWriteLock.h"
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace synth1x::host
{
std::vector<std::filesystem::path> librarySources(const std::filesystem::path& root);

// One census per uninterrupted batch of writes. Drop the lock and recount
// after a conflict prompt, since another instance may edit the library then.
class LibraryWriteBatch
{
public:
    LibrarySize check(const std::filesystem::path& root, const std::filesystem::path& destination,
                      const std::string& bytes);
    void committed(LibrarySize size) { used = size; }
    void unlock() { lock.reset(); }

private:
    std::optional<SettingsWriteLock> lock;
    LibrarySize used;
};
}
