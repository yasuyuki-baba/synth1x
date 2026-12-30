#include "LibraryCapacity.h"
#include "LibraryFiles.h"
#include "PatchLibrary.h"
#include <algorithm>
#include <stdexcept>

namespace synth1x::host
{
namespace fs = std::filesystem;

std::vector<fs::path> librarySources(const fs::path& root)
{
    std::vector<fs::path> files;
    for (const auto& item : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied))
    {
        if (item.is_symlink() || !item.is_regular_file() || libraryFileKind(item.path()) == LibraryFileKind::unsupported)
            continue;
        const auto first = libraryPathUtf8(*item.path().lexically_relative(root).begin());
        if (!first.starts_with(libraryWritePrefix) && !first.starts_with(".synth2-write-"))
            files.push_back(item.path());
    }
    // Recover an oversized directory predictably. Keep loose presets first
    // and admit archives as whole banks in path order.
    std::sort(files.begin(), files.end());
    std::stable_partition(files.begin(), files.end(), [](const auto& path) {
        return libraryFileKind(path) == LibraryFileKind::patch;
    });
    return files;
}

namespace
{
LibrarySize measure(const fs::path& file, const std::string* replacement = nullptr)
{
    if (libraryFileKind(file) == LibraryFileKind::patch)
    {
        const auto size = replacement ? replacement->size() : fs::file_size(file);
        return {1, size <= PatchLibrary::maximumPatchBytes ? static_cast<std::size_t>(size) : 0};
    }
    PatchLibrary bank;
    std::string error;
    if (!bank.openSource(file, replacement ? *replacement : PatchLibrary::readSource(file, error), error))
        return {1, 0}; // The browser shows a single error row for an unreadable source.
    return LibrarySize::bank(bank.patches());
}
}

LibrarySize LibraryWriteBatch::check(const fs::path& root, const fs::path& destination, const std::string& bytes)
{
    const auto path = fs::weakly_canonical(destination.parent_path()) / destination.filename();
    const auto relative = path.lexically_relative(root);
    if (relative.empty() || *relative.begin() == "..")
        return used; // Standalone export outside the library.

    if (!lock)
    {
        lock.emplace(root, ".library.lock");
        try
        {
            used = {};
            for (const auto& file : librarySources(root))
            {
                const auto size = measure(file);
                used.count += size.count;
                used.bytes += size.bytes;
            }
        }
        catch (...)
        {
            unlock();
            throw;
        }
    }
    auto next = used;
    if (fs::is_regular_file(fs::symlink_status(destination)))
    {
        const auto previous = measure(destination);
        next.count -= previous.count;
        next.bytes -= previous.bytes;
    }
    if (!next.include(measure(destination, &bytes)))
        throw std::runtime_error("Library limit exceeded (100,000 sounds or 512 MiB).");
    return next;
}
}
