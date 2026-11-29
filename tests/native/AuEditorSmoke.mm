#import <Cocoa/Cocoa.h>
#import <AudioUnit/AudioUnit.h>
#import <AudioUnit/AUCocoaUIView.h>
#include <cstdio>
#include <cstdlib>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

void exercise(AudioComponent component, bool attach, bool detach)
{
    AudioUnit unit = nullptr;
    require(AudioComponentInstanceNew(component, &unit) == noErr, "AU instance failed");
    UInt32 size = 0;
    Boolean writable = false;
    require(AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_CocoaUI,
        kAudioUnitScope_Global, 0, &size, &writable) == noErr, "Cocoa UI info failed");
    auto* info = static_cast<AudioUnitCocoaViewInfo*>(std::calloc(1, size));
    require(info != nullptr, "Cocoa UI allocation failed");
    require(AudioUnitGetProperty(unit, kAudioUnitProperty_CocoaUI,
        kAudioUnitScope_Global, 0, info, &size) == noErr, "Cocoa UI property failed");
    NSBundle* bundle = [NSBundle bundleWithURL:(NSURL*)info->mCocoaAUViewBundleLocation];
    require([bundle load], "Cocoa UI bundle failed");
    Class factoryClass = [bundle classNamed:(NSString*)info->mCocoaAUViewClass[0]];
    require(factoryClass != Nil, "Cocoa UI factory missing");
    NSObject<AUCocoaUIBase>* factory = [[factoryClass alloc] init];
    for (int cycle = 0; cycle < 5; ++cycle) {
        NSView* view = [factory uiViewForAudioUnit:unit withSize:NSMakeSize(1280, 840)];
        require(view != nil, "Cocoa UI view missing");
        if (attach) {
            NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 840)
                styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
            [window setReleasedWhenClosed:NO];
            [window setContentView:view];
            [window orderFront:nil];
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.03]];
            if (detach) [view removeFromSuperview];
            [window close];
            [window release];
        }
        std::fprintf(stderr, "attach=%d detach=%d cycle=%d passed\n", attach, detach, cycle + 1);
    }
    [factory release];
    const auto classes = (size - offsetof(AudioUnitCocoaViewInfo, mCocoaAUViewClass)) / sizeof(CFStringRef);
    for (size_t i = 0; i < classes; ++i) CFRelease(info->mCocoaAUViewClass[i]);
    CFRelease(info->mCocoaAUViewBundleLocation);
    std::free(info);
    require(AudioComponentInstanceDispose(unit) == noErr, "AU disposal failed");
}
}

int main(int argc, char** argv)
{
    @autoreleasepool {
        require(argc == 2, "Expected the AU bundle path");
        [NSApplication sharedApplication];
        NSBundle* bundle = [NSBundle bundleWithPath:[NSString stringWithUTF8String:argv[1]]];
        require(bundle && [bundle load], "AU bundle failed");
        NSArray* components = [[bundle infoDictionary] objectForKey:@"AudioComponents"];
        require([components count] == 1, "AU descriptor missing");
        NSDictionary* descriptor = [components objectAtIndex:0];
        auto url = (CFURLRef)[bundle bundleURL];
        CFBundleRef cfBundle = CFBundleCreate(nullptr, url);
        auto factory = reinterpret_cast<AudioComponentFactoryFunction>(CFBundleGetFunctionPointerForName(
            cfBundle, (CFStringRef)[descriptor objectForKey:@"factoryFunction"]));
        require(factory != nullptr, "AU factory missing");
        AudioComponentDescription description = {kAudioUnitType_MusicDevice, 'Sy1X', 'BABA', 0, 0};
        AudioComponent component = AudioComponentRegister(&description, CFSTR("Synth1X editor smoke"),
            [[descriptor objectForKey:@"version"] unsignedIntValue], factory);
        require(component != nullptr, "AU registration failed");
        exercise(component, false, false);
        exercise(component, true, false);
        exercise(component, true, true);
        CFRelease(cfBundle);
    }
    return 0;
}