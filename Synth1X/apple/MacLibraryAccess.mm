#include "MacLibraryAccess.h"
#include "host/LibraryFiles.h"
#include "host/LibraryUrlCache.h"
#include "host/PresetFiles.h"
#include "host/SettingsWriteLock.h"
#import <Foundation/Foundation.h>
#include <stdexcept>

namespace synth1x::host
{
namespace fs = std::filesystem;
namespace
{
constexpr auto bookmarkFile = "LibraryFolder.bookmark";
constexpr auto reselect = "Library access expired. Use Add... > Choose library folder... again.";

std::string bookmark(NSURL* folder)
{
    NSData* data = [folder bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
                   includingResourceValuesForKeys:@[NSURLPathKey] relativeToURL:nil error:nullptr];
    if (!data.length)
        throw std::runtime_error("Cannot remember access to this library folder.");
    return {static_cast<const char*>(data.bytes), data.length};
}

void saveBookmark(const fs::path& file, const std::string& bytes)
{
    std::string error;
    if (!writeLibraryFile(file, bytes, true, error))
        throw std::runtime_error(error);
}
}

class MacLibraryAccess::Scope
{
public:
    explicit Scope(const std::string& bytes)
    {
        NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        // Read the path captured at selection time before resolving a move.
        NSDictionary* values = [NSURL resourceValuesForKeys:@[NSURLPathKey] fromBookmarkData:data];
        NSString* path = values[NSURLPathKey];
        if ([path isKindOfClass:NSString.class] && path.isAbsolutePath && path.fileSystemRepresentation)
            bookmarkedRoot = path.fileSystemRepresentation;
        BOOL stale = NO;
        url = [NSURL URLByResolvingBookmarkData:data options:NSURLBookmarkResolutionWithSecurityScope |
               NSURLBookmarkResolutionWithoutUI | NSURLBookmarkResolutionWithoutMounting
               relativeToURL:nil bookmarkDataIsStale:&stale error:nullptr];
        if (![url startAccessingSecurityScopedResource])
            throw std::runtime_error(reselect);
        needsRenewal = stale;
    }

    ~Scope() { [url stopAccessingSecurityScopedResource]; }

    fs::path directory() const
    {
        const auto* path = url.fileSystemRepresentation;
        if (!path || !fs::is_directory(path))
            throw std::runtime_error(reselect);
        return path;
    }

    NSURL* url;
    fs::path bookmarkedRoot;
    bool needsRenewal;
};

MacLibraryAccess::MacLibraryAccess() = default;
MacLibraryAccess::~MacLibraryAccess() = default;

fs::path MacLibraryAccess::restore()
{
    @autoreleasepool
    {
        try
        {
            const auto settings = PresetFiles::settingsDirectory();
            const auto file = settings / bookmarkFile;
            if (!fs::exists(file))
            {
                const auto root = PresetFiles::configuredDirectory(settings);
                if (root != PresetFiles::defaultDirectory())
                    throw std::runtime_error(reselect); // Older builds saved only a path.
                active.reset();
                restoreError.clear();
                return root;
            }
            constexpr auto limit = 1024 * 1024;
            const auto saved = readLibraryFile(file, limit);
            auto next = std::make_unique<Scope>(saved);
            auto root = next->directory();
            if (next->needsRenewal || root != next->bookmarkedRoot)
            {
                // Never replace another instance's newer folder selection.
                const auto renewed = bookmark(next->url);
                const SettingsWriteLock lock(settings);
                if (readLibraryFile(file, limit) == saved)
                {
                    LibraryUrlCache(root, settings).restoreMovedLibrary(next->bookmarkedRoot);
                    saveBookmark(file, renewed);
                }
            }
            active = std::move(next);
            restoreError.clear();
            return root;
        }
        catch (const std::exception& e)
        {
            // Keep a previous working scope and catalog intact until the user chooses again.
            restoreError = e.what();
            return {};
        }
    }
}

bool MacLibraryAccess::choose(fs::path& directory, std::string& error)
{
    @autoreleasepool
    {
        try
        {
            const auto canonical = fs::canonical(directory);
            NSURL* picked = [NSURL fileURLWithFileSystemRepresentation:canonical.c_str()
                       isDirectory:YES relativeToURL:nil];
            const auto data = bookmark(picked);
            auto next = std::make_unique<Scope>(data);
            auto root = next->directory();
            const auto settings = PresetFiles::settingsDirectory();
            const SettingsWriteLock lock(settings);
            saveBookmark(settings / bookmarkFile, data);
            active = std::move(next);
            directory = std::move(root);
            restoreError.clear();
            error.clear();
            return true;
        }
        catch (const std::exception& e)
        {
            error = e.what();
            return false;
        }
    }
}
}
