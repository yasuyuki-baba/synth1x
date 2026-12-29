#include "../Synth1X.h"
#include "EditorControlTags.h"
#include "EditorControls.h"
#include "EditorStyle.h"
#include "editor/MobileEditorLayout.h"
#include "editor/MobilePresetFile.h"
#include "MobileDocuments.h"
#include <string_view>
#import <UIKit/UIKit.h>

using namespace iplug::igraphics;
using namespace synth1x::editor;
using namespace synth1x::editor::native;

void Synth1X::resizeMobileEditor(IGraphics& graphics,int width,int height)
{
    const auto layout=mobileEditorLayout(width,height,keyboardVisible);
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
    const auto header=mobileLibraryHeader(w);
    place(bankTag,header.summary);
    place(comparisonTag,header.comparison);
    place(copyATag,header.copyA);
    place(copyBTag,header.copyB);
    place(addTag,header.add);
    place(saveTag,header.save);
    place(tabsTag,header.tabs);

    const int y=layout.footer+12;
    place(statusTag,{20,y,w-620,24});
    place(versionTag,{w-580,y,224,28});
    place(oversamplingTag,{w-340,y,148,28});
    place(keyboardToggleTag,{w-180,y,160,28});
    // IVKeyboardControl uses its old target width to recompute the key positions.
    if(auto* keyboard=graphics.GetControlWithTag(keyboardTag))
        keyboard->SetRECT(IRECT(20,y+42,w-20,y+122));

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

    const EditorBounds panel{20,124,w-40,layout.footer-124};
    const auto midi=mobileMidiLayout(panel);
    place(midiPanelTag,panel);
    const auto& controls=editorMidiPanels().front().controls;
    for(std::size_t i=0;i<controls.size();++i)
        place(parameterTag+controls[i].parameter,midi.controls[i]);
    if(auto* control=graphics.GetControlWithTag(midiProgramsTag)) {
        auto* programs=control->As<ActionButtonControl>();
        const auto style=programs->GetStyle();
        programs->SetStyle(style.WithLabelText(style.labelText.WithSize(21.f)));
    }
    place(midiProgramsTag,midi.programs);

    const auto library=mobileLibraryLayout(layout);
    place(librarySearchTag,library.search);
    place(bankFilterTag,library.bank);
    place(previousBankTag,library.previous);
    place(nextBankTag,library.next);
    place(tagFilterTag,library.tags);
    place(favoritesTag,library.favorites);
    place(refreshTag,library.refresh);
    place(clearFiltersTag,library.clear);
    place(libraryMatchesTag,library.matches);
    place(libraryActivityTag,library.activity);
    place(libraryFiltersTag,library.filters);
    const auto& list=library.list;
    const auto columns=editorLibraryColumns(list.width);
    const auto heading=[&](int tag,int left,int right) {
        place(tag,{list.x+left,list.y-26,right-left,24});
    };
    heading(soundHeadingTag,columns.nameLeft,columns.nameRight);
    heading(bankHeadingTag,columns.bankLeft,columns.bankRight);
    heading(tagsHeadingTag,columns.tagsLeft,list.width-26);
    place(libraryListTag,list);
    if(auto* control=graphics.GetControlWithTag(libraryListTag))
        control->As<CatalogListControl>()->setVisibleRows(library.rows);
    place(selectedNameTag,library.manualLabel);
    place(tagsEditTag,library.manualTags);
    place(autoTagsTag,library.autoTags);
    graphics.SetAllControlsDirty();
}

void Synth1X::promptForLibraryUrl()
{
    if (!GetUI()) return;
    const std::weak_ptr<int> lifetime = dialogLifetime;
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"Add from URL"
        message:@"Enter a direct HTTPS link to a .sy1, .zip, .rar or .7z file. The full link is saved locally in plain text for Refresh. Avoid private tokens."
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.placeholder = @"https://";
        field.keyboardType = UIKeyboardTypeURL;
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.autocapitalizationType = UITextAutocapitalizationTypeNone;
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
    }];
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    UITextField* field = alert.textFields.firstObject;
    [alert addAction:[UIAlertAction actionWithTitle:@"Download" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction*) {
            if (!lifetime.expired() && field.text.length)
                addFromUrl(field.text.UTF8String);
        }]];
    presentMobileDialog(GetUI()->GetWindow(), alert);
}

void Synth1X::promptForMobileSave(const std::string& folder)
{
    const std::weak_ptr<int> lifetime = dialogLifetime;
    const auto generation = browserGeneration.load();
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"Save to Library"
        message:@"Enter a sound name and an optional folder, such as Live/Pads."
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.placeholder = @"Sound name";
        field.text = [NSString stringWithUTF8String:mobilePresetName(currentPatch).c_str()];
    }];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.placeholder = @"Folder (optional)";
        field.text = [NSString stringWithUTF8String:folder.c_str()];
    }];
    for (UITextField* field in alert.textFields) {
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.autocapitalizationType = UITextAutocapitalizationTypeNone;
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
    }
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    UITextField* name = alert.textFields.firstObject;
    UITextField* bank = alert.textFields.lastObject;
    [alert addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction*) {
            if (lifetime.expired()) return;
            NSCharacterSet* separators = NSCharacterSet.whitespaceAndNewlineCharacterSet;
            const auto path = mobilePresetPath([name.text stringByTrimmingCharactersInSet:separators].UTF8String ?: "",
                                               [bank.text stringByTrimmingCharactersInSet:separators].UTF8String ?: "");
            if (generation != browserGeneration.load())
                browserStatus = "Comparison changed. Choose Save again.";
            else if (path.empty())
                browserStatus = "Enter a valid sound name and library folder.";
            else {
                writePreset(catalog.root() / path, true);
                return;
            }
            refreshBrowser();
        }]];
    presentMobileDialog(GetUI()->GetWindow(), alert);
}

void Synth1X::exportMobilePreset()
{
    if (!GetUI()) return;
    const std::weak_ptr<int> lifetime = dialogLifetime;
    try
    {
        // Export a snapshot. Picking a destination must not clear the edited
        // marker, replace the library selection or change either A/B slot.
        exportMobileDocument(GetUI()->GetWindow(), mobilePresetName(currentPatch) + ".sy1",
            presetText(currentPatch, browserGeneration.load(), nullptr),
            [this, lifetime](std::string error) {
                if (lifetime.expired()) return;
                browserStatus = error.empty() ? "Preset exported." : error;
                refreshBrowser();
            });
    }
    catch (const std::exception& e)
    {
        browserStatus = e.what();
        refreshBrowser();
    }
}
