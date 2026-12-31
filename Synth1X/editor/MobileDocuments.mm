#include "MobileDocuments.h"
#include "host/LibraryFiles.h"
#include "host/PatchLibrary.h"
#include <exception>
#include <memory>
#include <stdexcept>
#include <utility>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>
#import <objc/runtime.h>

@interface Synth1XDocumentDelegate : NSObject <UIDocumentPickerDelegate>
@property(nonatomic, copy) void (^picked)(NSArray<NSURL*>*);
@end

@implementation Synth1XDocumentDelegate
- (void)documentPicker:(UIDocumentPickerViewController*)picker didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    if (urls.count) self.picked(urls);
}
@end

namespace synth1x::editor::native
{
void presentMobileDialog(void* view, UIViewController* dialog)
{
    // iPlug2 may call the menu action during the popover's dismissal.
    __weak UIView* editor = (__bridge UIView*)view;
    UIViewController* presenter = editor.window.rootViewController;
    void (^show)(void) = ^{
        if (editor.window && !presenter.presentedViewController)
            [presenter presentViewController:dialog animated:YES completion:nil];
    };
    UIViewController* previous = presenter.presentedViewController;
    if (previous.isBeingDismissed &&
        [previous.transitionCoordinator animateAlongsideTransition:nil
            completion:^(id<UIViewControllerTransitionCoordinatorContext>) { show(); }])
        return;
    dispatch_async(dispatch_get_main_queue(), show);
}

namespace
{
namespace fs = std::filesystem;
using namespace synth1x::host;

void presentPicker(void* view, UIDocumentPickerViewController* picker, void (^picked)(NSArray<NSURL*>*))
{
    // The picker has a weak delegate. Its own lifetime covers both the
    // selection and cancellation paths, including interactive dismissal.
    Synth1XDocumentDelegate* delegate = [Synth1XDocumentDelegate new];
    delegate.picked = picked;
    static char delegateKey;
    objc_setAssociatedObject(picker, &delegateKey, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    picker.delegate = delegate;
    presentMobileDialog(view, picker);
}

void runDocumentTask(dispatch_block_t work, std::function<void(std::string)> failed)
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            try { work(); }
            catch (const std::exception& e)
            {
                const std::string error = e.what();
                dispatch_async(dispatch_get_main_queue(), ^{ failed(error); });
            }
        }
    });
}

struct Staging
{
    const fs::path root = fs::path(NSTemporaryDirectory().fileSystemRepresentation) / NSUUID.UUID.UUIDString.UTF8String;

    Staging()
    {
        if (!fs::create_directory(root)) throw std::runtime_error("Cannot create a temporary folder.");
    }
    ~Staging()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

struct ScopedAccess
{
    NSURL* url;
    explicit ScopedAccess(NSURL* source) : url([source startAccessingSecurityScopedResource] ? source : nil) {}
    ~ScopedAccess() { [url stopAccessingSecurityScopedResource]; }
};

// Files providers can download a placeholder or substitute a different
// URL while coordinating. Keep all provider I/O inside the accessor.
template<class Read>
void readDocument(NSURL* url, Read read)
{
    NSError* error = nil;
    __block std::exception_ptr failure;
    NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
    [coordinator coordinateReadingItemAtURL:url options:NSFileCoordinatorReadingWithoutChanges error:&error
        byAccessor:^(NSURL* available) {
            try { read(fs::path(available.fileSystemRepresentation)); }
            catch (...) { failure = std::current_exception(); }
        }];
    if (failure) std::rethrow_exception(failure);
    if (error) throw std::runtime_error(error.localizedDescription.UTF8String);
}

void stageFile(NSURL* url, const fs::path& destination)
{
    const auto kind = libraryFileKind(destination);
    if (kind == LibraryFileKind::unsupported)
        throw std::runtime_error("Choose a .sy1x.xml, .sy1x, .sy1, .zip, .rar or .7z file.");
    fs::create_directories(destination.parent_path());
    readDocument(url, [&](const fs::path& source) {
        const auto limit = isLibraryArchive(kind) ? PatchLibrary::maximumBankBytes : PatchLibrary::maximumPatchBytes;
        if (!fs::is_regular_file(fs::symlink_status(source)) || fs::file_size(source) > limit)
            throw std::runtime_error("The selected file is unavailable or exceeds the size limit.");
        fs::copy_file(source, destination);
    });
}

void stageFolder(NSURL* url, const fs::path& destination)
{
    std::vector<fs::path> files;
    readDocument(url, [&](const fs::path& root) {
        for (const auto& item : fs::recursive_directory_iterator(root))
            if (!item.is_symlink() && item.is_regular_file() && libraryFileKind(item.path()) != LibraryFileKind::unsupported)
                files.push_back(item.path().lexically_relative(root));
    });
    if (files.empty()) throw std::runtime_error("No supported sounds found in the folder.");
    for (const auto& file : files)
    {
        @autoreleasepool {
            NSURL* child = [url URLByAppendingPathComponent:[NSString stringWithUTF8String:file.c_str()]];
            stageFile(child, destination / file);
        }
    }
}
}

void pickMobileDocuments(void* view, bool folder, std::function<void(ReadMobileDocuments)> selected)
{
    // Providers can identify an unregistered .sy1x.xml, .sy1x or .sy1 simply as public.data.
    // Validate the actual extensions before copying anything to the library.
    UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[folder ? UTTypeFolder : UTTypeData] asCopy:NO];
    picker.allowsMultipleSelection = !folder;
    presentPicker(view, picker, ^(NSArray<NSURL*>* urls) {
        selected([urls, folder, staging = std::shared_ptr<Staging>{}]() mutable {
            @autoreleasepool { staging = std::make_shared<Staging>(); }
            std::vector<std::string> paths;
            for (NSURL* url in urls)
            {
                @autoreleasepool {
                    if (!url.isFileURL) throw std::runtime_error("Select a file in Files.");
                    ScopedAccess access(url);
                    const fs::path name(url.lastPathComponent.fileSystemRepresentation);
                    if (name.empty() || name.has_parent_path() || name == "." || name == "..")
                        throw std::runtime_error("Invalid selection.");
                    const auto destination = staging->root / std::to_string(paths.size()) / name;
                    if (folder) stageFolder(url, destination);
                    else stageFile(url, destination);
                    paths.push_back(libraryPathUtf8(destination));
                }
            }
            return paths;
        });
    });
}

void confirmMobileReplace(void* view, const std::string& message, std::function<void()> replace)
{
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"Replace existing preset?"
        message:[NSString stringWithUTF8String:message.c_str()] preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Replace" style:UIAlertActionStyleDestructive
        handler:^(UIAlertAction*) { replace(); }]];
    presentMobileDialog(view, alert);
}

void promptMobileRename(void* view, const std::string& currentName, std::function<void(const char*)> submit)
{
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"Rename preset"
        message:@"Change the patch name and filename. Unsaved edits will stay unsaved."
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.placeholder = @"Sound name";
        field.text = [NSString stringWithUTF8String:currentName.c_str()];
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.autocapitalizationType = UITextAutocapitalizationTypeNone;
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
    }];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    UITextField* field = alert.textFields.firstObject;
    [alert addAction:[UIAlertAction actionWithTitle:@"Rename" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction*) {
            submit([field.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].UTF8String ?: "");
        }]];
    presentMobileDialog(view, alert);
}

void exportMobileDocument(void* view, std::string filename, std::string contents,
                          std::function<void(std::string)> completion)
{
    __weak UIView* editor = (__bridge UIView*)view;
    runDocumentTask(^{
        const fs::path name(filename);
        if (name.has_parent_path() || !isXmlPatchFile(name))
            throw std::runtime_error("Invalid preset filename.");
        auto staging = std::make_shared<Staging>();
        const auto path = staging->root / name;
        std::string error;
        if (!writeLibraryFile(path, contents, false, error)) throw std::runtime_error(error);
        NSURL* file = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:NO relativeToURL:nil];
        dispatch_async(dispatch_get_main_queue(), ^{
            UIView* target = editor;
            if (!target.window) return;
            UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc]
                initForExportingURLs:@[file] asCopy:YES];
            presentPicker((__bridge void*)target, picker, ^(NSArray<NSURL*>*) {
                (void)staging; // Keep the file through the picker's copy.
                completion({});
            });
        });
    }, completion);
}
}
