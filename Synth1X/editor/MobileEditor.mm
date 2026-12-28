#include "../Synth1X.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "editor/MobileEditorLayout.h"
#include <string_view>
#import <UIKit/UIKit.h>

using namespace iplug::igraphics;
using namespace synth1x::editor;
using namespace synth1x::editor::native;

void Synth1X::resizeMobileEditor(IGraphics& graphics,int width,int height)
{
    const auto layout=mobileEditorLayout(width,height,keyboardVisible,page==0);
    const int w=layout.width;
    graphics.Resize(w,layout.height,layout.scale,false);
    UIView* view=(__bridge UIView*)graphics.GetWindow();
    if(view.superview)
        view.center=CGPointMake(CGRectGetMidX(view.superview.bounds),CGRectGetMidY(view.superview.bounds));

    const auto place=[&](int tag,EditorBounds bounds) {
        if(auto* control=graphics.GetControlWithTag(tag))
            control->SetTargetAndDrawRECTs(rect(bounds));
    };
    // Leave the brand at the left and give the patch name the flexible space.
    place(headerTag,{0,0,w,118});
    place(presetTag,{220,16,w-500,62});
    place(previousPatchTag,{w-272,16,42,62});
    place(nextPatchTag,{w-224,16,42,62});
    place(parameterTag+editorMasterVolumeControl.parameter,{w-176,12,96,68});
    place(parameterTag+editorPanControl.parameter,{w-80,12,60,68});
    const int tabs=std::min(360,w/3);
    const int compare=w-tabs-310;
    place(bankTag,{20,82,compare-28,30});
    place(comparisonTag,{compare,82,72,30});
    place(copyATag,{compare+80,82,52,30});
    place(copyBTag,{compare+140,82,52,30});
    place(addTag,{compare+200,82,80,30});
    place(tabsTag,{w-tabs-20,82,tabs,30});

    const int y=layout.footer+12;
    place(statusTag,{20,y,w-620,24});
    place(versionTag,{w-580,y,224,28});
    place(oversamplingTag,{w-340,y,148,28});
    place(keyboardToggleTag,{w-180,y,160,28});
    // IVKeyboardControl uses its old target width to recompute the key positions.
    if(auto* keyboard=graphics.GetControlWithTag(keyboardTag))
        keyboard->SetRECT(IRECT(20,y+42,w-20,y+122));

    if(page==0)
    {
        for(std::size_t i=0;i<editorPanels().size();++i)
        {
            const auto& panel=editorPanels()[i];
            const auto mapped=[&](EditorBounds bounds) {
                return mapEditorBounds(bounds,panel.bounds,layout.panels[i]);
            };
            place(panelTag+int(i),layout.panels[i]);
            for(std::size_t cell=0;cell<panel.controls.size();++cell)
                place(parameterTag+panel.controls[cell].parameter,mapped(editorControlBounds(panel,cell)));
            if(std::string_view(panel.title)=="DELAY")
            {
                auto line=editorDelayTimingBounds;
                line.height/=3;
                for(int n=0;n<3;++n,line.y+=line.height)
                    place(delayTimingTag+n,mapped(line));
            }
        }
    }
    graphics.SetAllControlsDirty();
}
