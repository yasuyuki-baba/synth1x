#include "LibraryDownload.h"
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

using synth1x::editor::native::LibraryDownload;

static bool allowedURL(NSURL* url)
{
    return url.host.length && [url.scheme.lowercaseString isEqualToString:@"https"] &&
           !url.user && !url.password;
}

// Use iPlug2's per-format Objective-C prefix when a DAW loads several formats.
#ifdef CONCAT
#define LibraryDownloadDelegate CONCAT(LibraryDownloadDelegate_)
#else
#define LibraryDownloadDelegate Synth1XLibraryDownloadDelegate
#endif
@interface LibraryDownloadDelegate : NSObject <NSURLSessionDataDelegate>
{
@public
    LibraryDownload* download;
    dispatch_semaphore_t finished;
    const char* failure;
@private
    unsigned redirects;
}
@end

@implementation LibraryDownloadDelegate
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response newRequest:(NSURLRequest*)request
    completionHandler:(void (^)(NSURLRequest*))complete
{
    if (++redirects > 5 || !allowedURL(request.URL))
        failure = "The download redirect was refused.";
    complete(failure || download->cancelled.load() ? nil : request);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task
    didReceiveResponse:(NSURLResponse*)response
    completionHandler:(void (^)(NSURLSessionResponseDisposition))complete
{
    const NSInteger status = [response isKindOfClass:[NSHTTPURLResponse class]] ?
        [(NSHTTPURLResponse*)response statusCode] : 0;
    if (status == 304 && download->conditional())
        download->notModified = true;
    else if (status != 200)
        failure = "The server did not return the requested file.";
    else if (response.expectedContentLength > static_cast<int64_t>(download->limit))
        failure = "The download exceeds the file size limit.";
    complete(failure || download->cancelled.load() ? NSURLSessionResponseCancel : NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data
{
    if (!download->notModified && !download->append(data.bytes, data.length))
        [task cancel];
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
    if (error && !failure)
        failure = error.code == NSURLErrorTimedOut ? "The download timed out." : "The HTTPS download failed.";
    [session finishTasksAndInvalidate];
}

- (void)URLSession:(NSURLSession*)session didBecomeInvalidWithError:(NSError*)error
{
    if (error && !failure)
        failure = "The HTTPS session failed.";
    dispatch_semaphore_signal(finished);
}
@end

namespace synth1x::editor::native
{
void downloadLibraryFile(LibraryDownload& request)
{
    @autoreleasepool {
        if (request.cancelled.load()) return;
        NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:request.url.c_str()]];
        if (!allowedURL(url)) {
            request.error = "Enter a direct HTTPS link without credentials.";
            return;
        }
        NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        config.HTTPCookieStorage = nil;
        config.HTTPShouldSetCookies = NO;
        config.URLCredentialStorage = nil;
        config.URLCache = nil;
        config.timeoutIntervalForRequest = 15;
        config.timeoutIntervalForResource = 90;

        LibraryDownloadDelegate* delegate = [LibraryDownloadDelegate new];
        delegate->download = &request;
        delegate->finished = dispatch_semaphore_create(0);
        NSURLSession* session = [NSURLSession sessionWithConfiguration:config delegate:delegate delegateQueue:nil];
        NSOperationQueue* queue = session.delegateQueue;
        NSMutableURLRequest* message = [NSMutableURLRequest requestWithURL:url];
        if (!request.ifNoneMatch.empty())
            [message setValue:[NSString stringWithUTF8String:request.ifNoneMatch.c_str()]
                forHTTPHeaderField:@"If-None-Match"];
        if (!request.ifModifiedSince.empty())
            [message setValue:[NSString stringWithUTF8String:request.ifModifiedSince.c_str()]
                forHTTPHeaderField:@"If-Modified-Since"];
        NSURLSessionDataTask* task = [session dataTaskWithRequest:message];
        [task resume];
        // Only the library worker waits. Invalidation is the final callback
        // on the session's serial delegate queue, including after cancellation.
        while (dispatch_semaphore_wait(delegate->finished, dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC))) {
            if (request.cancelled.load()) {
                [task cancel];
                dispatch_semaphore_wait(delegate->finished, DISPATCH_TIME_FOREVER);
                break;
            }
        }
        [queue waitUntilAllOperationsAreFinished];
        if (request.cancelled.load() || !request.error.empty()) return;
        if (delegate->failure) {
            request.error = delegate->failure;
            return;
        }
        if (!request.notModified) {
            NSHTTPURLResponse* response = (NSHTTPURLResponse*)task.response;
            if (const char* value = [response valueForHTTPHeaderField:@"ETag"].UTF8String)
                request.etag = value;
            if (const char* value = [response valueForHTTPHeaderField:@"Last-Modified"].UTF8String)
                request.lastModified = value;
        }
    }
}
}
