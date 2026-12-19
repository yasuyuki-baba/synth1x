#include "../Synth1X.h"
#include "EditorPaletteWindow.h"
#include "EditorStyle.h"
#include "EditorBackgroundImage.h"
#include "host/EditorPaletteStore.h"
#include "host/PresetFiles.h"

using namespace synth1x::editor::native;

#if defined(WASM_UI_API)
void Synth1X::loadPalettePreferences() {}
void Synth1X::showPaletteEditor() {}
void Synth1X::updatePaletteEditor() {}
void Synth1X::closePaletteEditor() {}
#else
void Synth1X::loadPalettePreferences()
{
    try {
        palettePreferenceError.clear();
        auto next=editorPalette;
        if(synth1x::host::EditorPaletteStore::load(synth1x::host::PresetFiles::settingsDirectory()/"palette.xml",next,palettePreferenceError) && validateBackgroundImage(next,palettePreferenceError))
            editorPalette=std::move(next);
        else browserStatus=palettePreferenceError;
    } catch(const std::exception& exception){palettePreferenceError=exception.what();browserStatus=palettePreferenceError;}
}
void Synth1X::showPaletteEditor()
{
    if(paletteWindow){paletteWindow->raise();return;}
    auto* graphics=GetUI();if(!graphics)return;
    releaseComputerNotes();
    auto window=std::make_shared<EditorPaletteWindow>(editorPalette);
    if(!window->open(graphics->GetWindow())) {
        browserStatus="Could not open the palette editor.";refreshBrowser();return;
    }
    paletteEdit.begin(editorPalette);paletteWindow=std::move(window);
    if(!palettePreferenceError.empty())paletteWindow->reportError(palettePreferenceError);
}
void Synth1X::updatePaletteEditor()
{
    if(!paletteWindow)return;
    const auto update=paletteWindow->poll();if(!update)return;
    if(update->action==EditorPaletteWindow::Action::cancel) {
        paletteEdit.cancel(editorPalette);paletteWindow.reset();
    } else {
        editorPalette=update->palette;
        if(update->action==EditorPaletteWindow::Action::apply) {
            std::string error;
            try {
                if(synth1x::host::EditorPaletteStore::save(synth1x::host::PresetFiles::settingsDirectory()/"palette.xml",editorPalette,error)) {
                    palettePreferenceError.clear();paletteEdit.apply();paletteWindow.reset();
                } else paletteWindow->reportError(error);
            } catch(const std::exception& exception){paletteWindow->reportError(exception.what());}
        }
    }
    if(auto* graphics=GetUI())refreshPalette(*graphics,editorPalette);
}
void Synth1X::closePaletteEditor()
{
    if(!paletteWindow)return;
    paletteEdit.cancel(editorPalette);paletteWindow.reset();
    if(auto* graphics=GetUI())refreshPalette(*graphics,editorPalette);
}
#endif
