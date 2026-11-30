#import <Cocoa/Cocoa.h>
#include "editor/EditorWindowBounds.h"
#include <cstdio>
#include <initializer_list>

@interface Synth1XFlippedTestView : NSView
@end
@implementation Synth1XFlippedTestView
- (BOOL)isFlipped { return YES; }
@end

int main()
{
    @autoreleasepool {
        for(bool flipped : {false,true}) {
            NSView* parent=flipped ? [[Synth1XFlippedTestView alloc] initWithFrame:NSMakeRect(0,0,1280,1200)]
                                   : [[NSView alloc] initWithFrame:NSMakeRect(0,0,1280,1200)];
            NSView* editor=[[NSView alloc] initWithFrame:NSMakeRect(12,0,1280,840)];
            [parent addSubview:editor];
            for(const auto height : {1200.,840.,1400.}) {
                [parent setBounds:NSMakeRect(0,7,1280,height)];
                synth1x::editor::native::alignEditorToParentTop(editor);
                const auto frame=[editor frame];
                const auto bounds=[parent bounds];
                const auto top=flipped ? NSMinY(frame) : NSMaxY(frame);
                const auto expected=flipped ? NSMinY(bounds) : NSMaxY(bounds);
                if(top!=expected || frame.origin.x!=12 || frame.size.height!=840) {
                    std::fprintf(stderr,"Editor top alignment failed\n");
                    return 1;
                }
            }
            [editor removeFromSuperview];
            [editor release];
            [parent release];
        }
    }
    return 0;
}