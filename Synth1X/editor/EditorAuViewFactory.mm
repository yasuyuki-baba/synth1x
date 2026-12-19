#import <Cocoa/Cocoa.h>
#import <AudioUnit/AudioUnit.h>
#import <AudioUnit/AUCocoaUIView.h>
#include "config.h"
#include "IPlugAPIBase.h"

@interface AUV2_VIEW_CLASS : NSObject <AUCocoaUIBase>
@end

@implementation AUV2_VIEW_CLASS
- (unsigned)interfaceVersion { return 0; }
- (NSString*)description { return @"Synth1X View"; }

- (NSView*)uiViewForAudioUnit:(AudioUnit)unit withSize:(NSSize)preferredSize
{
    // This property is the SDK's AU wrapper-to-editor bridge.
    constexpr AudioUnitPropertyID objectProperty = UINT32_MAX - 100;
    iplug::IPlugAPIBase* plugin = nullptr;
    UInt32 size = sizeof(plugin);
    if (AudioUnitGetProperty(unit, objectProperty, kAudioUnitScope_Global, 0,
                             &plugin, &size) != noErr || !plugin || !plugin->HasUI())
        return nil;

    // OpenWindow on an existing IGraphicsMac closes its old NSView. That view
    // calls the delegate's CloseWindow, deleting the graphics still executing
    // OpenWindow. Finish delegate-owned teardown before asking for a new view.
    plugin->CloseWindow();
    return static_cast<NSView*>(plugin->OpenWindow(nullptr));
}
@end