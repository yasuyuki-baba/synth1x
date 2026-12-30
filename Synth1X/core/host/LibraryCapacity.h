#pragma once
#include "LibraryFiles.h"
#include "SettingsWriteLock.h"
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace synth1x::host
{
std::vector<std::filesystem::path> librarySources(const std::filesystem::path& root);

// One census per uninterrupted batch of writes. Drop the lock and recount
// across conflict prompts and downloads. Only decoded sizes keyed by the
// exact compressed contents survive an unlock, never the directory totals.
class LibraryWriteBatch
{
public:
    LibrarySize check(const std::filesystem::path& root, const std::filesystem::path& destination,
                      const std::string& bytes);
    void committed(LibrarySize size) { used = size; }
    void unlock() { lock.reset(); }

private:
    LibrarySize measure(const std::filesystem::path& file, const std::string* replacement = nullptr);

    std::optional<SettingsWriteLock> lock;
    LibrarySize used;
    std::map<std::pair<LibraryFileKind, LibraryDigest>, LibrarySize> bankSizes;
};
}
