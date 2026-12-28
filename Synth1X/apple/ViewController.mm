#import "IPlugAUViewController.h"

// Let the SDK create the instrument and attach its IGraphics editor. The
// macOS controller normally finds a project-specific nib in the AU framework.
@interface Synth1XViewController : IPLUG_AUVIEWCONTROLLER
@end

@implementation Synth1XViewController
#if TARGET_OS_OSX
- (void)loadView
{
    self.view = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 840)] autorelease];
}
#else
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithRed:25./255 green:25./255 blue:28./255 alpha:1];
}
#endif
@end
