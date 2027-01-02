#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudioKit/CoreAudioKit.h>
#include "SmokeHost.h"
#include "host/ParameterInfo.h"

namespace smoke
{
namespace
{
// Pump the main run loop while the extension process connects. Deliver both
// completion handlers on this thread, including callbacks from a worker queue.
void waitFor(bool (^ready)(), const char* message)
{
    const auto deadline = [NSDate dateWithTimeIntervalSinceNow:15.0];
    while (!ready() && deadline.timeIntervalSinceNow > 0)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
    require(ready(), message);
}

void checkEditor(AUAudioUnit* unit)
{
    __block NSViewController* controller = nil;
    [unit requestViewControllerWithCompletionHandler:^(NSViewController* view) {
        dispatch_async(dispatch_get_main_queue(), ^{ controller = view; });
    }];
    waitFor(^bool { return controller != nil; }, "AUv3 editor unavailable");
    // Reattach the remote editor without restarting its AU.
    for (int cycle = 0; cycle < 2; ++cycle) {
        NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 840)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.releasedWhenClosed = NO;
        window.contentViewController = controller;
        [window orderFront:nil];
        waitFor(^bool { return controller.view.window == window && !NSIsEmptyRect(controller.view.bounds); },
                "AUv3 editor did not attach");
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.15]];
        window.contentViewController = nil;
        [window close];
    }
}

class AUv3Host final : public Host
{
public:
    explicit AUv3Host(const std::filesystem::path& app)
    {
        [NSApplication sharedApplication];
        require(std::filesystem::is_directory(app / "Contents/PlugIns/Synth1XUnit.appex"),
                "Missing embedded Synth1XUnit.appex");
        constexpr UInt32 flags = kAudioComponentFlag_IsV3AudioUnit;
        const AudioComponentDescription description = {kAudioUnitType_MusicDevice, 'Sy1X', 'BABA', flags, flags};
        __block AUAudioUnit* loaded = nil;
        __block NSError* failure = nil;
        [AUAudioUnit instantiateWithComponentDescription:description options:kAudioComponentInstantiation_LoadOutOfProcess
            completionHandler:^(AUAudioUnit* instance, NSError* error) {
                dispatch_async(dispatch_get_main_queue(), ^{ loaded = instance; failure = error; });
            }];
        waitFor(^bool { return loaded || failure; }, "Timed out loading AUv3");
        require(loaded != nil, failure ? failure.localizedDescription.UTF8String : "AUv3 failed to load");
        unit = loaded;
        require(unit.outputBusses.count == 1 && unit.inputBusses.count == 0, "Unexpected AUv3 bus layout");
        const auto count = synth1x::host::processorParameterCount + 1; // Includes Oversampling.
        require(unit.parameterTree.allParameters.count == count, "Unexpected AUv3 parameter count");
        for (int id = 0; id < count; ++id)
            require([unit.parameterTree parameterWithAddress:id] != nil, "Missing AUv3 parameter address");
        checkEditor(unit);
        AVAudioFormat* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:sampleRate channels:2];
        NSError* error = nil;
        require([unit.outputBusses[0] setFormat:format error:&error], "AUv3 stereo format rejected");
        unit.maximumFramesToRender = frames;
    }

    ~AUv3Host() override
    {
        if (unit.renderResourcesAllocated) [unit deallocateRenderResources];
    }

    void load(const State& state) override
    {
        @autoreleasepool {
            process = nil;
            send = nil;
            if (unit.renderResourcesAllocated) [unit deallocateRenderResources];
            NSDictionary* current = unit.fullState;
            require([current[@kAUPresetDataKey] isKindOfClass:[NSData class]] &&
                    [current[@kAUPresetTypeKey] unsignedIntValue] == 'aumu' &&
                    [current[@kAUPresetSubtypeKey] unsignedIntValue] == 'Sy1X' &&
                    [current[@kAUPresetManufacturerKey] unsignedIntValue] == 'BABA',
                    "Unexpected macOS Audio Unit session identity");
            // v0.2.8 AUv2 ClassInfo used this dictionary with a raw Synth1X
            // session in data. A host must be able to pass it to AUv3 as is.
            unit.fullState = @{
                @kAUPresetVersionKey: @(0x00000208),
                @kAUPresetTypeKey: @('aumu'),
                @kAUPresetSubtypeKey: @('Sy1X'),
                @kAUPresetManufacturerKey: @('BABA'),
                @kAUPresetNameKey: @"Init",
                @kAUPresetDataKey: [NSData dataWithBytes:state.data() length:state.size()]
            };
            NSError* error = nil;
            require([unit allocateRenderResourcesAndReturnError:&error], "AUv3 resource allocation failed");
            process = unit.renderBlock;
            send = unit.scheduleMIDIEventBlock;
            require(process && send, "AUv3 audio or MIDI callback missing");
            position = 0;
        }
    }

    void render(Block& output, Midi midi) override
    {
        if (midi != Midi::none) {
            const bool on = midi == Midi::noteOn;
            const UInt8 message[] = {UInt8(on ? 0x90 : 0x80), 69, UInt8(on ? 127 : 0)};
            send(position, 0, sizeof(message), message);
        }
        struct Buffers { UInt32 count; AudioBuffer channels[2]; } buffers{
            2, {{1, UInt32(frames * sizeof(float)), output[0].data()},
                {1, UInt32(frames * sizeof(float)), output[1].data()}}};
        AudioTimeStamp time{};
        time.mFlags = kAudioTimeStampSampleTimeValid;
        time.mSampleTime = position;
        AudioUnitRenderActionFlags flags = 0;
        const auto status = process(&flags, &time, frames, 0, reinterpret_cast<AudioBufferList*>(&buffers), nil);
        require(status == noErr, "AUv3 render failed: " + std::to_string(status));
        position += frames;
    }

private:
    AUAudioUnit* unit = nil;
    AURenderBlock process = nil;
    AUScheduleMIDIEventBlock send = nil;
    AUEventSampleTime position = 0;
};
}

std::unique_ptr<Host> makeAUv3(const std::filesystem::path& app)
{
    @autoreleasepool {
        return std::make_unique<AUv3Host>(app);
    }
}
}
