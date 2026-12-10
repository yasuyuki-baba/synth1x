#include "Synth1X.h"
#include "host/PatchLibrary.h"
#include "editor/EditorPages.h"

#include <emscripten/bind.h>

extern std::unique_ptr<iplug::IPlugWasmUI> gPlug;

void Synth1X::SendMidiMsgFromUI(const iplug::IMidiMsg& msg)
{
    if(!EM_ASM_INT({return window.synth1xPlayMidi?.($0,$1,$2) ?? false;},
        msg.mStatus,msg.mData1,msg.mData2))
        iplug::Plugin::SendMidiMsgFromUI(msg);
}

bool Synth1X::handleWebComputerKey(int code, bool up, bool modified)
{
    auto* graphics=GetUI();
    if(!graphics || !keyboardVisible || graphics->GetControlInTextEntry()) {
        releaseComputerNotes();
        return false;
    }
    return computerKeyboard.key(code,up,modified,[this](int note,int velocity) {
        sendComputerNote(note,velocity);
    });
}

void Synth1X::releaseWebComputerKeys()
{
    releaseComputerNotes();
}

int Synth1X::openWebBank(const std::string& name,const std::string& bytes,std::string& error)
{
    if(EM_ASM_INT({return window.synth1xBankPatchInFlight?.() ?? false;})){
        error="Wait for the current patch to load.";return 0;
    }
    if(bytes.size()<2 || bytes[0]!='P' || bytes[1]!='K'){
        error="The ZIP bank could not be read.";return 0;
    }
    synth1x::host::PatchLibrary bank;
    if(!bank.openSource("bank.zip",bytes,error))return 0;
    std::vector<synth1x::host::CatalogPatch> entries;
    entries.reserve(bank.patches().size());
    synth1x::host::ProcessorBridge scratch;
    for(const auto& patch:bank.patches()) {
        const auto index=entries.size();
        entries.emplace_back();
        auto& item=entries.back();
        item.id="web:"+std::to_string(browserGeneration.load())+":"+std::to_string(index);
        item.bankId="web";item.bankName=name;item.patch=patch;
        item.program=static_cast<int>(index);item.archiveEntry=patch.entry;item.location=patch.entry;
        synth1x::host::analyzeCatalogPatch(item,scratch);
    }
    const auto count=static_cast<int>(entries.size());
    EM_ASM({window.synth1xCancelQueuedBankPatch?.();});
    webPatchState.clear();webPatchId.clear();
    catalog.replaceSnapshot(std::move(entries));
    ++browserGeneration;
    catalogLoaded=true;
    libraryFilter={};selectedPatchId.clear();keyboardPatchId.clear();resultOffset=0;
    browserStatus="Loaded "+std::to_string(count)+" patches.";
    showPage(synth1x::editor::editorLibraryView);
    refreshBrowser();
    return count;
}

bool Synth1X::selectWebPatch(const synth1x::host::CatalogPatch& item)
{
    if(EM_ASM_INT({return window.synth1xBankPatchInFlight?.() ?? false;}))return false;
    synth1x::host::ProcessorBridge candidate;
    candidate.setOversamplingFactor(processor.oversamplingFactor());
    if(!candidate.loadProgram(item.patch.text,item.program,browserStatus,item.patch.name))return false;
    webPatchId=item.id;
    webPatchState=candidate.saveState();
    browserStatus=EM_ASM_INT({return window.iPlugController?.audioContext?.state === 'running';})
        ? "Loading patch..." : "Patch queued. Press Start Audio.";
    EM_ASM({window.synth1xSendBankPatch(HEAPU8.slice($0,$0+$1));},webPatchState.data(),webPatchState.size());
    return true;
}

void Synth1X::finishWebPatch(bool loaded)
{
    if(webPatchState.empty())return;
    const auto* item=catalog.findPatch(webPatchId);
    if(loaded && item && processor.tryRestoreState(webPatchState.data(),static_cast<int>(webPatchState.size()))) {
        selectedPatchId=keyboardPatchId=item->id;
        currentPatch=item->patch.name;
        browserStatus.clear();
        browser.capture(processor);
        syncParametersFromProcessor();
        SendCurrentParamValuesFromDelegate();
    } else browserStatus="The audio engine did not confirm the patch.";
    webPatchState.clear();
    webPatchId.clear();
    refreshBrowser();
}

namespace {
emscripten::val openBank(const std::string& name,const std::string& bytes)
{
    auto result=emscripten::val::object();
    std::string error;
    const int count=gPlug ? static_cast<Synth1X&>(*gPlug).openWebBank(name,bytes,error) : 0;
    if(count)result.set("count",count);
    else result.set("error",error.empty() ? std::string("Editor is not ready.") : error);
    return result;
}
void finishPatch(bool loaded)
{
    if(gPlug)static_cast<Synth1X&>(*gPlug).finishWebPatch(loaded);
}
}

EMSCRIPTEN_BINDINGS(synth1x_web_bank)
{
    emscripten::function("synth1xOpenBank",&openBank);
    emscripten::function("synth1xFinishPatch",&finishPatch);
    emscripten::function("synth1xComputerKey",+[](int code,bool up,bool modified) {
        return gPlug && static_cast<Synth1X&>(*gPlug).handleWebComputerKey(code,up,modified);
    });
    emscripten::function("synth1xReleaseComputerKeys",+[]() {
        if(gPlug)static_cast<Synth1X&>(*gPlug).releaseWebComputerKeys();
    });
}
