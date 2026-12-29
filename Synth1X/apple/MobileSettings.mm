#import <Foundation/Foundation.h>
#include "SettingsWriteLock.h"

namespace synth1x::host
{
namespace fs = std::filesystem;

fs::path mobileSettingsDirectory(const fs::path& previous)
{
    @autoreleasepool
    {
        NSURL* container = [NSFileManager.defaultManager
            containerURLForSecurityApplicationGroupIdentifier:@SYNTH1X_IOS_APP_GROUP];
        if (!container)
            return previous; // Allow development builds without group provisioning.
        const auto support = fs::path(container.fileSystemRepresentation) / "Library/Application Support";
        const auto shared = support / "Synth1X";
        if (!fs::exists(shared) && fs::is_directory(fs::symlink_status(previous)))
        {
            // Two hosts can open the extension at once. Publish the entire old
            // library, metadata and URL index together, keeping the original intact.
            const SettingsWriteLock lock(support);
            if (!fs::exists(shared))
            {
                const auto staged = support / "Synth1X.migrating";
                fs::remove_all(staged);
                fs::copy(previous, staged, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
                fs::rename(staged, shared);
            }
        }
        return shared;
    }
}
}
