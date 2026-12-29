#import <Foundation/Foundation.h>
#include <filesystem>
#include <stdexcept>

namespace synth1x::host
{
// A sandboxed save panel can grant access to a single file. Ask macOS for
// a private staging directory on the same volume so publication stays atomic.
std::filesystem::path macReplacementDirectory(const std::filesystem::path& destination)
{
    @autoreleasepool
    {
        NSURL* file = [NSURL fileURLWithFileSystemRepresentation:destination.c_str() isDirectory:NO relativeToURL:nil];
        NSError* error = nil;
        NSURL* directory = [NSFileManager.defaultManager URLForDirectory:NSItemReplacementDirectory
            inDomain:NSUserDomainMask appropriateForURL:file create:YES error:&error];
        if (!directory)
            throw std::runtime_error(error.localizedDescription.UTF8String ?: "Cannot prepare the selected file.");
        return std::filesystem::path(directory.fileSystemRepresentation);
    }
}
}
