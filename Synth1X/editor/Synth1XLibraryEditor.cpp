#include "editor/EditorLibraryInteraction.h"
#include "../Synth1X.h"
#ifdef OS_IOS
#include "MobileDocuments.h"
#endif
#include "EditorControls.h"
#include "EditorStyle.h"
#include "IPopupMenuControl.h"
#include "EditorControlTags.h"
#include "LibraryDownload.h"
#include "host/LibraryFiles.h"
#include "editor/EditorPages.h"
#include "editor/EditorBankMenu.h"
#include "editor/EditorLibraryNavigation.h"
#include "editor/EditorLibraryScroll.h"
#include <cmath>
#include "editor/EditorPresetDisplay.h"
#include "editor/EditorPresetFile.h"
#include <algorithm>
#include <set>
#include <map>
#include <stdexcept>
#include <chrono>
#include "patch/PatchFormat.h"

using namespace iplug;
using namespace iplug::igraphics;
using namespace synth1x::editor::native;

namespace {
synth1x::host::LibraryUrlResponse fetchLibraryUrl(const synth1x::host::LibraryUrl& source,
    const synth1x::host::LibraryValidators& headers, std::atomic<bool>& stop)
{
    LibraryDownload request(source.url, source.limit, stop);
    request.ifNoneMatch = headers.etag;
    request.ifModifiedSince = headers.lastModified;
    downloadLibraryFile(request);
    if (!request.error.empty()) throw std::runtime_error(request.error);
    return {std::move(request.bytes), {std::move(request.etag), std::move(request.lastModified)}, request.notModified};
}

constexpr auto urlHint = "Paste a direct HTTPS link to a .sy1x.xml, .sy1x, .sy1, .zip, .rar or .7z file and press Enter";
#if defined(OS_MAC)
// AppKit filters by the last extension. The library checks the complete suffix.
constexpr auto importTypes = "xml sy1x sy1 zip rar 7z";
constexpr auto saveType = "xml";
#elif !defined(OS_IOS)
constexpr auto importTypes = "sy1x.xml sy1x sy1 zip rar 7z";
constexpr auto saveType = "sy1x.xml";
#endif
std::vector<synth1x::editor::EditorBankMenuRow> libraryBankRows(const std::vector<synth1x::host::CatalogBank>& banks)
{
    std::vector<std::pair<std::string,std::string>> entries;
    for(const auto& bank:banks)entries.emplace_back(bank.id,bank.name);
    return synth1x::editor::editorBankMenuRows(synth1x::editor::editorBankMenu(entries));
}
}

std::size_t Synth1X::libraryRows()
{
    if(auto* graphics=GetUI())
        if(auto* control=graphics->GetControlWithTag(libraryListTag))
            return control->As<CatalogListControl>()->rows();
    return CatalogListControl::defaultRows;
}

void Synth1X::refreshBrowser()
{
    auto *graphics = GetUI();
    if (!graphics)
    {
        // A pending save or import can finish after the editor closes.
        publishBrowser();
        return;
    }
#ifdef _WIN32
    std::replace(libraryFilter.bankId.begin(), libraryFilter.bankId.end(), '\\', '/');
#endif
    const auto banks = catalog.banks();
    if (catalogLoaded && !libraryFilter.bankId.empty() &&
        std::none_of(catalog.patches().begin(), catalog.patches().end(),
                     [&](const auto &patch) { return patch.bankId == libraryFilter.bankId; }))
        libraryFilter.bankId.clear();
    auto matches = catalog.search(libraryFilter);
    if(catalogLoaded)resultOffset=synth1x::editor::editorLibraryScrollOffset(matches.size(),libraryRows(),resultOffset);
    publishBrowser();
    const auto setText = [&](int tag, const std::string &value)
    {
        if (auto *c = graphics->GetControlWithTag(tag))
        {
            c->As<ITextControl>()->SetStr(value.c_str());
            c->SetDirty(false);
        }
    };
    const auto setButton = [&](int tag, const std::string &value)
    {
        if (auto *c = graphics->GetControlWithTag(tag))
        {
            c->As<IVButtonControl>()->SetLabelStr(value.c_str());
            c->SetDirty(false);
        }
    };
    const auto status=synth1x::editor::editorLibraryStatus({libraryJob.valid(),catalogLoaded,
        libraryFilter.registeredOnly,libraryOperation,catalog.patches().size(),matches.size(),libraryRows(),resultOffset});
    setText(bankTag,status.summary);
    if(auto* control=graphics->GetControlWithTag(libraryActivityTag)) {
        if(libraryJob.valid() && !control->GetAnimationFunction())control->SetAnimation(DefaultAnimationFunc,1100);
        else if(!libraryJob.valid() && control->GetAnimationFunction()) {
            control->SetAnimation(nullptr);control->SetDirty(false);
        }
    }
    const auto selected = std::find_if(catalog.patches().begin(), catalog.patches().end(),
                                       [&](const auto &p) { return p.id == selectedPatchId; });
    const bool canEdit = selected != catalog.patches().end();
    const bool modified=browser.modified(processor);
    const auto display=synth1x::editor::editorPresetDisplay(currentPatch,
        canEdit ? selected->bankName : std::string{},modified,
        canEdit ? selected->tags : std::vector<std::string>{},
        canEdit ? selected->visibleAutomaticTags() : std::vector<std::string>{});
    if(auto* c=graphics->GetControlWithTag(presetTag))
        c->As<PresetDisplayControl>()->setDisplay(display);
    if(auto* control=graphics->GetControlWithTag(comparisonTag)) {
        control->SetValue(displayedSlot);control->SetDirty(false);
        control->SetDisabled(libraryJob.valid());
        control->SetTooltip("Switch A/B. Each side keeps its sound and edits; Library loads affect the selected side.");
    }
    for(const auto tag:{copyATag,copyBTag})if(auto* control=graphics->GetControlWithTag(tag)) {
        control->SetDisabled(libraryJob.valid());
        control->SetTooltip(tag==copyATag ? "Replace B with A, including edits." : "Replace A with B, including edits.");
    }
    setButton(addTag, activeDownload ? "Cancel" : "Add...");
    if (auto* button = graphics->GetControlWithTag(addTag))
        button->SetDisabled(libraryJob.valid() && !activeDownload);
    if (auto* button = graphics->GetControlWithTag(saveTag))
        button->SetDisabled(libraryJob.valid());
    setText(statusTag,browserStatus);
    setText(librarySearchTag, libraryFilter.query);
    std::string bankLabel = "All banks";
    for (const auto &bank : banks)
        if (bank.id == libraryFilter.bankId)
        {
            bankLabel = bank.name;
            break;
        }
    const auto bankRows=libraryBankRows(banks);
    for(const auto& [tag,direction]:{std::pair{previousBankTag,-1},std::pair{nextBankTag,1}})
        if(auto* control=graphics->GetControlWithTag(tag)) {
            control->SetDisabled(!synth1x::editor::editorAdjacentBank(bankRows,libraryFilter.bankId,direction));
            control->SetTooltip(direction<0 ? "Previous bank" : "Next bank");
        }
    if(auto* control=graphics->GetControlWithTag(bankFilterTag)) {
        control->As<FilterButtonControl>()->setLabel(bankLabel);
        control->SetTooltip(bankLabel.c_str());
    }
    if(auto* control=graphics->GetControlWithTag(librarySearchTag))
        control->SetTooltip("Search names, banks and tags. Use several words to narrow results. Drop .sy1x.xml, .sy1x, .sy1, .zip, .rar or .7z files onto the sound list to add sounds.");
    const auto& selectedTags=libraryFilter.selectedTags;
    const auto tagLabel=selectedTags.empty() ? std::string("All tags") : selectedTags.size()==1 ? selectedTags.front() : "Tags: "+std::to_string(selectedTags.size())+" (all)";
    if(auto* control=graphics->GetControlWithTag(tagFilterTag)) {
        control->As<FilterButtonControl>()->setLabel(tagLabel);
        control->SetTooltip(("Match all selected tags: "+synth1x::host::PatchCatalog::tagText(selectedTags)).c_str());
    }
    setButton(favoritesTag, libraryFilter.favoritesOnly ? "Favorites: on" : "Favorites: off");
    using Kind=synth1x::editor::LibraryFilterKind;
    std::vector<synth1x::editor::EditorLibraryFilter> activeFilters;
    if(!libraryFilter.bankId.empty())activeFilters.push_back({Kind::bank,libraryFilter.bankId,"Bank: "+bankLabel});
    if(!libraryFilter.query.empty())activeFilters.push_back({Kind::query,libraryFilter.query,"Search: "+libraryFilter.query});
    if(libraryFilter.favoritesOnly)activeFilters.push_back({Kind::favorites,{},"Favorites"});
    if(libraryFilter.registeredOnly)activeFilters.push_back({Kind::registration,{},"Registered sounds"});
    for(const auto& tag:selectedTags)activeFilters.push_back({Kind::tag,tag,"Tag: "+tag});
    if(auto* control=graphics->GetControlWithTag(libraryFiltersTag))
        control->As<LibraryFiltersControl>()->setFilters(std::move(activeFilters));
    if(auto* control=graphics->GetControlWithTag(libraryMatchesTag))
        control->SetTooltip(libraryJob.valid() ? status.emptyDetail.c_str() : "Matching sounds. Ctrl/Cmd+F: Search. Up/Down: Browse. Enter: Load. Click a filter to remove only that condition.");
    if (auto *c = graphics->GetControlWithTag(libraryListTag)) {
        c->As<CatalogListControl>()->setEmptyMessage(status.emptyTitle,status.emptyDetail);
        c->As<CatalogListControl>()->setResults(std::move(matches), resultOffset);
    }
    setText(selectedNameTag,"Manual tags");
    setText(tagsEditTag, canEdit ? synth1x::host::PatchCatalog::tagText(selected->tags) : "");
    const auto tagHelp=canEdit
        ? "Manual tags for " + selected->patch.name + ". Separate tags with commas; Enter saves. Muted tags in the list are automatic."
        : std::string("Select a sound to edit its tags.");
    for(const auto tag:{selectedNameTag,tagsEditTag})
        if(auto* control=graphics->GetControlWithTag(tag))control->SetTooltip(tagHelp.c_str());
    // The save worker can be moving the selected file and its user metadata.
    const bool saving = libraryJob.valid() && (libraryOperation == synth1x::editor::LibraryOperation::saveSound ||
                                               libraryOperation == synth1x::editor::LibraryOperation::renameSound);
    for (const auto tag : {libraryListTag, midiProgramsTag, tagsEditTag, autoTagsTag})
        if (auto* control = graphics->GetControlWithTag(tag))
            control->SetDisabled(saving || (tag == tagsEditTag && !canEdit));
    if(auto* control=graphics->GetControlWithTag(autoTagsTag))
        control->SetTooltip("Hide or restore automatic tags for the selected sound.");
    setText(libraryMatchesTag,status.matches);
}

bool Synth1X::handleLibraryKey(const IKeyPress& key,bool up)
{
    auto* graphics=GetUI();
    if(!graphics || graphics->GetControlInTextEntry())return false;
    if(auto* menu=graphics->GetPopupMenuControl();menu && menu->GetExpanded())return false;
    if(key.C && !key.A && !key.S && (key.VK=='F' || key.VK=='f')) {
        if(!up) {
            releaseComputerNotes();showPage(synth1x::editor::editorLibraryView);
            if(auto* search=graphics->GetControlWithTag(librarySearchTag)) {
                auto* control=search->As<SearchControl>();
                graphics->CreateTextEntry(*control,control->GetText(),control->GetRECT(),control->GetStr());
            }
        }
        return true;
    }
    if(page!=synth1x::editor::editorLibraryView || key.C || key.A || key.S)return false;
    using Action=synth1x::editor::LibraryNavigation;
    std::optional<Action> action;
    switch(key.VK) {
        case kVK_UP:action=Action::previous;break;
        case kVK_DOWN:action=Action::next;break;
        case kVK_PRIOR:action=Action::pagePrevious;break;
        case kVK_NEXT:action=Action::pageNext;break;
        case kVK_HOME:action=Action::first;break;
        case kVK_END:action=Action::last;break;
        case kVK_RETURN:case kVK_ESCAPE:break;
        default:return false;
    }
    if(up)return true;
    const auto matches=catalog.search(libraryFilter);
    if(matches.empty())return true;
    const auto locate=[&](const std::string& id)->std::optional<std::size_t> {
        for(std::size_t i=0;i<matches.size();++i)if(catalog.patches()[matches[i]].id==id)return i;
        return {};
    };
    if(key.VK==kVK_ESCAPE) {
        keyboardPatchId.clear();
        if(auto current=locate(selectedPatchId))resultOffset=synth1x::editor::editorLibraryReveal(matches.size(),libraryRows(),resultOffset,*current);
        refreshBrowser();return true;
    }
    auto current=locate(keyboardPatchId);
    if(!current)current=locate(selectedPatchId);
    if(key.VK==kVK_RETURN) {
        const auto position=current.value_or(std::min(static_cast<std::size_t>(resultOffset),matches.size()-1));
        keyboardPatchId=catalog.patches()[matches[position]].id;
        loadLibraryPatch(matches[position]);return true;
    }
    const auto next=synth1x::editor::editorLibraryNavigation(matches.size(),libraryRows(),current,static_cast<std::size_t>(resultOffset),*action);
    keyboardPatchId=catalog.patches()[matches[*next]].id;
    resultOffset=synth1x::editor::editorLibraryReveal(matches.size(),libraryRows(),resultOffset,*next);refreshBrowser();return true;
}

void Synth1X::changeFilter(const char *query)
{
    libraryFilter.query = query;
    keyboardPatchId.clear();
    resultOffset = 0;
    browserStatus.clear();
    showPage(synth1x::editor::editorLibraryView);
    refreshBrowser();
}

void Synth1X::showPresetMenu(IControl *) { showPage(synth1x::editor::editorLibraryView); }

void Synth1X::selectBank(const std::string& id)
{
    libraryFilter.registeredOnly=false;
    libraryFilter.registeredIds.clear();
    libraryFilter.bankId=id;
    keyboardPatchId.clear();resultOffset=0;browserStatus.clear();refreshBrowser();
}

void Synth1X::stepBank(int direction)
{
    const auto next=synth1x::editor::editorAdjacentBank(libraryBankRows(catalog.banks()),libraryFilter.bankId,direction);
    if(next)selectBank(*next);
}

void Synth1X::showBankMenu(IControl *caller)
{
    presetMenu = std::make_unique<IPopupMenu>("Banks");
    const auto rows=libraryBankRows(catalog.banks());
    presetMenu->SetFunction([this,rows](IPopupMenu* menu) {
        const auto* item=menu->GetChosenItem();
        if(!item || item->GetTag()<0 || static_cast<std::size_t>(item->GetTag())>=rows.size())return;
        const auto& row=rows[item->GetTag()];
        if(!row.selectable)return;
        selectBank(row.bankId);
    });
    for(std::size_t i=0;i<rows.size();++i) {
        const auto& row=rows[i];
        const auto label=std::string(row.depth*3,' ')+row.label;
        const int flags=!row.selectable ? IPopupMenu::Item::kDisabled :
            libraryFilter.bankId==row.bankId ? IPopupMenu::Item::kChecked : 0;
        presetMenu->AddItem(new IPopupMenu::Item(label.c_str(),flags,static_cast<int>(i)));
    }
    showScrollableLibraryMenu(caller,caller->GetRECT());
}
void Synth1X::showScrollableLibraryMenu(IControl* caller,const IRECT& bounds)
{
    auto* graphics=caller->GetUI();
    // The pinned SDK's custom popup has no wheel handler. Use the platform
    // menu for long bank/tag lists; keep unrelated menus custom-rendered.
    auto* popup=graphics->GetPopupMenuControl();
    const bool restorePopup=popup!=nullptr;
    const auto popupText=popup ? popup->GetText() : DEFAULT_TEXT;
    graphics->RemovePopupMenuControl();
    graphics->CreatePopupMenu(*caller,*presetMenu,bounds);
    if(restorePopup)
    {
        graphics->AttachPopupMenuControl(popupText);
        refreshPopupPalette(*graphics, currentPalette());
    }
}

void Synth1X::toggleTagFilter(const std::string& tag)
{
    if(!synth1x::editor::editorToggleLibraryTag(libraryFilter.selectedTags,tag)) {
        browserStatus="Select up to 32 tags.";refreshBrowser();return;
    }
    libraryFilter.tag.clear();keyboardPatchId.clear();
    resultOffset=0;browserStatus.clear();refreshBrowser();
}

void Synth1X::removeLibraryFilter(const synth1x::editor::EditorLibraryFilter& filter)
{
    using Kind=synth1x::editor::LibraryFilterKind;
    switch(filter.kind) {
        case Kind::query:libraryFilter.query.clear();break;
        case Kind::bank:libraryFilter.bankId.clear();break;
        case Kind::tag: {
            const auto key=synth1x::editor::editorLibraryTagKey(filter.value);
            std::erase_if(libraryFilter.selectedTags,[&](const auto& tag) {
                return synth1x::editor::editorLibraryTagKey(tag)==key;
            });
            libraryFilter.tag.clear();break;
        }
        case Kind::favorites:libraryFilter.favoritesOnly=false;break;
        case Kind::registration:
            libraryFilter.registeredOnly=false;libraryFilter.registeredIds.clear();break;
    }
    keyboardPatchId.clear();resultOffset=0;browserStatus.clear();refreshBrowser();
}

void Synth1X::showFilterMenu(IControl* caller,const std::vector<synth1x::editor::EditorLibraryFilter>& filters,const IRECT& bounds)
{
    presetMenu=std::make_unique<IPopupMenu>("Remove filter");
    for(const auto& filter:filters)presetMenu->AddItem(("Remove "+filter.label).c_str());
    presetMenu->SetFunction([this,filters](IPopupMenu* menu) {
        const int index=menu->GetChosenItemIdx();
        if(index>=0 && static_cast<std::size_t>(index)<filters.size())removeLibraryFilter(filters[index]);
    });
    showScrollableLibraryMenu(caller,bounds);
}

void Synth1X::showTagMenu(IControl *caller)
{
    const auto lower=synth1x::editor::editorLibraryTagKey;
    std::map<std::string,std::string> unique;
    auto scoped=libraryFilter;scoped.tag.clear();scoped.selectedTags.clear();scoped.query.clear();
    for(auto i:catalog.search(scoped))for(const auto& tag:catalog.patches()[i].allTags())unique.emplace(lower(tag),tag);
    for(const auto& tag:libraryFilter.selectedTags)unique.emplace(lower(tag),tag);
    std::vector<std::string> tags;for(const auto& [key,label]:unique)tags.push_back(label);
    const auto selected=[&](const auto& tag) {return std::any_of(libraryFilter.selectedTags.begin(),libraryFilter.selectedTags.end(),[&](const auto& other){return lower(tag)==lower(other);});};
    presetMenu=std::make_unique<IPopupMenu>("Tags (match all)");
    presetMenu->AddItem("All tags",-1,libraryFilter.selectedTags.empty() ? IPopupMenu::Item::kChecked : 0);
    for(const auto& tag:tags)presetMenu->AddItem(tag.c_str(),-1,selected(tag) ? IPopupMenu::Item::kChecked : 0);
    presetMenu->SetFunction([this,tags](IPopupMenu* menu) {
        const int index=menu->GetChosenItemIdx();
        if(index<0 || index>static_cast<int>(tags.size()))return;
        if(index>0){toggleTagFilter(tags[index-1]);return;}
        libraryFilter.tag.clear();libraryFilter.selectedTags.clear();keyboardPatchId.clear();
        resultOffset=0;browserStatus.clear();refreshBrowser();
    });
    showScrollableLibraryMenu(caller,caller->GetRECT());
}

void Synth1X::showAutomaticTagMenu(IControl* caller)
{
    const auto found=std::find_if(catalog.patches().begin(),catalog.patches().end(),
        [&](const auto& patch){return patch.id==selectedPatchId;});
    if(found==catalog.patches().end())return;
    const auto id=found->id;
    const auto tags=found->visibleAutomaticTags();
    presetMenu=std::make_unique<IPopupMenu>("Automatic tags");
    if(tags.empty())presetMenu->AddItem("No automatic tags",-1,IPopupMenu::Item::kDisabled);
    else for(const auto& tag:tags)presetMenu->AddItem(("Hide: "+tag).c_str());
    const int restoreIndex=presetMenu->NItems();
    presetMenu->AddItem("Restore hidden tags",-1,found->hiddenTags.empty() ? IPopupMenu::Item::kDisabled : 0);
    presetMenu->SetFunction([this,id,tags,restoreIndex](IPopupMenu* menu) {
        const int index=menu->GetChosenItemIdx();
        std::string error;
        if(index==restoreIndex)catalog.restoreAutomaticTags(id,error);
        else if(index>=0 && index<static_cast<int>(tags.size()))catalog.hideAutomaticTag(id,tags[index],error);
        else return;
        browserStatus=error;refreshBrowser();
    });
    showScrollableLibraryMenu(caller,caller->GetRECT());
}

void Synth1X::showProgramAssignment(IControl* caller, const std::string& id, float x, float y)
{
    std::array<std::string, synth1x::host::PatchCatalog::programCount> assignments;
    if (!catalog.readProgramAssignments(assignments, browserStatus)) {
        refreshBrowser();
        return;
    }

    presetMenu = std::make_unique<IPopupMenu>("Assign Program Change");
    populateProgramChoices(*presetMenu, id, assignments);
    caller->GetUI()->CreatePopupMenu(*caller, *presetMenu, IRECT(x,y,x+1,y+1));
}

void Synth1X::populateProgramChoices(IPopupMenu& choices, const std::string& id,
    const std::array<std::string, synth1x::host::PatchCatalog::programCount>& assignments)
{
    const std::weak_ptr<int> lifetime = dialogLifetime;
    choices.SetFunction([this, lifetime, id](IPopupMenu* menu) {
        if (lifetime.expired())
            return;
        if (auto* item = menu->GetChosenItem()) {
            const int number = item->GetTag();
            if (catalog.assignProgram(number, id, browserStatus))
                browserStatus = "Assigned PC " + std::to_string(number) + ".";
            refreshBrowser();
        }
    });
    constexpr int pageSize = 16;
    for (int first = 0; first < static_cast<int>(assignments.size()); first += pageSize) {
        auto* range = new IPopupMenu();
        const auto title = "PC " + std::to_string(first) + "-" + std::to_string(first + pageSize - 1);
        choices.AddItem(title.c_str(), range);
        for (int number = first; number < first + pageSize; ++number) {
            std::string label = "PC " + std::to_string(number);
            const auto& assigned = assignments[number];
            if (!assigned.empty())
                label += assigned == id ? " (this sound)" : " (assigned)";
            range->AddItem(new IPopupMenu::Item(label.c_str(),
                assigned.empty() ? 0 : IPopupMenu::Item::kDisabled, number));
        }
    }
}

void Synth1X::showProgramAssignments(IControl* caller)
{
    std::array<std::string, synth1x::host::PatchCatalog::programCount> assignments;
    if (!catalog.readProgramAssignments(assignments, browserStatus)) {
        refreshBrowser();
        return;
    }

    presetMenu = std::make_unique<IPopupMenu>("Program Change");
    const auto* selected = catalog.findPatch(selectedPatchId);
    if (selected && selected->favorite && selected->error.empty())
    {
        auto* choices = new IPopupMenu();
        presetMenu->AddItem(("Assign " + selected->patch.name + "...").c_str(), choices);
        populateProgramChoices(*choices, selected->id, assignments);
    }
    else
        presetMenu->AddItem("Load a favorite to assign it", -1, IPopupMenu::Item::kDisabled);
    const std::weak_ptr<int> lifetime = dialogLifetime;
    for (int number = 0; number < static_cast<int>(assignments.size()); ++number) {
        const auto& id = assignments[number];
        if (id.empty())
            continue;
        const auto* patch = catalog.findPatch(id);
        const std::string name = patch ? patch->patch.name : "Unavailable sound";
        const std::string label = "PC " + std::to_string(number) + " - " + name;
        auto* actions = new IPopupMenu();
        actions->AddItem("Remove assignment");
        presetMenu->AddItem(label.c_str(), actions);
        actions->SetFunction([this, lifetime, number, id](IPopupMenu* menu) {
            if (lifetime.expired() || !menu->GetChosenItem())
                return;
            if (catalog.clearProgram(number, id, browserStatus))
                browserStatus = "Removed PC " + std::to_string(number) + ".";
            refreshBrowser();
        });
    }
    showScrollableLibraryMenu(caller, caller->GetRECT());
}

void Synth1X::stepPatch(int direction)
{
    const auto matches = catalog.search(libraryFilter);
    if (matches.empty())
        return;
    const auto found = std::find_if(matches.begin(), matches.end(),
                                    [&](auto i) { return catalog.patches()[i].id == selectedPatchId; });
    const auto next =
        found == matches.end()
            ? (direction > 0 ? 0 : static_cast<int>(matches.size()) - 1)
            : (static_cast<int>(found - matches.begin()) + direction + static_cast<int>(matches.size())) %
                  static_cast<int>(matches.size());
    resultOffset = synth1x::editor::editorLibraryReveal(matches.size(),libraryRows(),resultOffset,next);
    loadLibraryPatch(matches[next]);
}

void Synth1X::loadLibraryPatch(std::size_t index)
{
    // A scan builds a separate catalog. Audition can use the current snapshot
    // while the worker checks the filesystem.
    if (index >= catalog.patches().size() ||
        (libraryJob.valid() && libraryOperation != synth1x::editor::LibraryOperation::scan))
        return;
    loadCatalogPatch(catalog.patches()[index]);
    refreshBrowser();
}
void Synth1X::showImportConflict()
{
    if (importPrompt && !conflictShown && GetUI())
    {
        // A second conflict may arrive while the previous popup is closing.
        // CreatePopupMenu would ignore it and leave the worker waiting.
        if (auto* popup = GetUI()->GetPopupMenuControl(); popup && popup->GetState() != IPopupMenuControl::kCollapsed)
            return;
        std::unique_lock lock(importPrompt->mutex);
        if (importPrompt->alive && importPrompt->pending && !importPrompt->answered)
        {
            conflictShown = true;
            auto prompt = importPrompt;
            auto filename = prompt->path.filename().u8string();
            lock.unlock();
            browserStatus = "File already exists: " + std::string(filename.begin(), filename.end());
            conflictMenu = std::make_unique<IPopupMenu>("File already exists");
            for (auto text : {"Replace", "Keep both", "Skip", "Replace all", "Keep both for all", "Skip all"})
                conflictMenu->AddItem(text);
            conflictMenu->SetFunction(
                [this, prompt](IPopupMenu *menu)
                {
                    int i = menu->GetChosenItemIdx();
                    {
                        std::lock_guard lock(prompt->mutex);
                        prompt->choice = {i < 0 ? synth1x::host::FileConflict::skip
                                                : static_cast<synth1x::host::FileConflict>(i % 3),
                                          i < 0 || i >= 3};
                        prompt->answered = true;
                        prompt->pending = false;
                    }
                    prompt->changed.notify_all();
                    conflictShown = false;
                });
            if (auto *caller = GetUI()->GetControlWithTag(bankTag))
                GetUI()->CreatePopupMenu(*caller, *conflictMenu, caller->GetRECT());
            refreshBrowser();
        }
    }
}

void Synth1X::pollLibraryJob()
{
    if (libraryJob.valid() && libraryJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try
        {
            applyLibraryJob(libraryJob.get());
        }
        catch (const std::exception &e)
        {
            activeDownload.reset();
            browserStatus = e.what();
        }
        refreshBrowser();
    }
    // The native menu supports touch navigation and scrolling. Wait until
    // the custom Add popup has finished its own callback and animation.
    if (unlinkMenuPending && GetUI())
    {
        const auto* popup = GetUI()->GetPopupMenuControl();
        if (!popup || popup->GetState() == IPopupMenuControl::kCollapsed)
        {
            unlinkMenuPending = false;
            if (auto* caller = GetUI()->GetControlWithTag(addTag)) showUnlinkMenu(caller);
        }
    }
    if (catalogReloadPending && !libraryJob.valid())
    {
        catalogReloadPending = false;
        reloadCatalog(true);
    }
}

void Synth1X::applyLibraryJob(LibraryJob result)
{
    using synth1x::editor::LibraryOperation;
    const auto operation = libraryOperation;
    const bool current = result.generation == browserGeneration.load();
    const bool succeeded = result.error.empty() &&
        (operation != LibraryOperation::addSounds || result.imported.catalogReady);
    if (succeeded && operation != LibraryOperation::download && operation != LibraryOperation::exportSound)
    {
        // Auditioning during Refresh changes the active sound, but the
        // registered list still needs the new members of linked banks.
        if (operation == LibraryOperation::scan && result.catalog.root() == catalog.root())
            result.catalog.updateRegistration(libraryFilter, catalog);
        // Keep the previous source in result.catalog until both A/B slots are updated.
        std::swap(catalog, result.catalog);
        catalogLoaded = true;
    }
    switch (operation)
    {
        case LibraryOperation::scan:
            activeDownload.reset();
            if (succeeded && !catalog.scanWarning().empty())
                browserStatus = catalog.scanWarning() + (result.status.empty() ? "" : " / " + result.status);
            else if (!succeeded || !result.status.empty())
                browserStatus = succeeded ? result.status : result.error;
            break;
        case LibraryOperation::download:
        {
            const auto request = std::move(activeDownload);
            if (request->load() || !current)
                browserStatus = "Download cancelled.";
            else if (!succeeded)
            {
                browserStatus = result.error;
                if (auto* ui = GetUI())
                    ui->ShowMessageBox(browserStatus.c_str(), "Add from URL", kMB_OK);
            }
            else
                startImport({}, std::move(result.downloaded));
            break;
        }
        case LibraryOperation::addSounds:
            if (current)
            {
                libraryFilter = {};
                libraryFilter.registeredOnly = !result.imported.ids.empty();
                libraryFilter.registeredIds = std::move(result.imported.ids);
                resultOffset = 0;
                browserStatus = std::to_string(result.imported.imported) + " files registered, " +
                    std::to_string(result.imported.skipped) + " skipped, " +
                    std::to_string(result.imported.errors.size()) + " errors";
                if (!result.imported.errors.empty())
                    browserStatus += " / " + result.imported.errors.front();
            }
            else
                browserStatus = result.error;
            break;
        case LibraryOperation::exportSound:
            browserStatus = succeeded ? "Preset exported." : result.error;
            break;
        case LibraryOperation::renameSound:
        case LibraryOperation::saveSound:
            if (!current || !succeeded)
            {
                browserStatus = result.error;
                break;
            }
            {
                // A concurrent host save must see the new file ID, title and
                // processor snapshot together, even before the next redraw.
                std::lock_guard lock(sessionMutex);
                if (stateRestored.load() || result.generation != browserGeneration.load()) break;
                if (result.replacedId.empty())
                    libraryFilter = {};
                else
                {
                    std::replace(libraryFilter.registeredIds.begin(), libraryFilter.registeredIds.end(),
                                 result.replacedId, result.savedId);
                    const auto* before = result.catalog.findPatch(result.replacedId);
                    const auto* after = catalog.findPatch(result.savedId);
                    if (operation == LibraryOperation::renameSound && before && after)
                        comparison.renameLibraryPatch(processor, *before, *after);
                    else
                        comparison.remapLibraryId(result.replacedId, result.savedId);
                }
                browserGeneration.fetch_add(1);
                selectedPatchId = keyboardPatchId = result.savedId;
                currentPatch = result.savedName;
                if (operation == LibraryOperation::saveSound) browser.baseline = result.savedBaseline;
                sessionBrowser = captureBrowser();
            }
            resultOffset = 0;
            browserStatus = operation == LibraryOperation::renameSound ? "Preset renamed." : "Preset saved.";
            {
                auto matches = catalog.search(libraryFilter);
                if (!result.replacedId.empty() && std::none_of(matches.begin(), matches.end(),
                    [&](auto index) { return catalog.patches()[index].id == selectedPatchId; }))
                {
                    libraryFilter = {};
                    matches = catalog.search(libraryFilter);
                }
                for (std::size_t i = 0; i < matches.size(); ++i)
                    if (catalog.patches()[matches[i]].id == selectedPatchId)
                    {
                        resultOffset = synth1x::editor::editorLibraryReveal(matches.size(), libraryRows(), resultOffset, i);
                        break;
                    }
            }
            if (operation == LibraryOperation::saveSound) showPage(synth1x::editor::editorLibraryView);
            break;
    }
}

void Synth1X::reloadCatalog(bool refreshUrls)
{
    if (libraryJob.valid())
    {
        if (refreshUrls)
        {
            catalogReloadPending = true;
            browserStatus = "Refresh queued...";
            refreshBrowser();
        }
        return;
    }
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
    if (!macLibrary.error().empty())
    {
        browserStatus = macLibrary.error();
        refreshBrowser();
        return;
    }
#endif
    // Editor open, folder changes and MIDI lookups always use the disk snapshot.
    auto stop = refreshUrls ? std::make_shared<std::atomic<bool>>(false) : nullptr;
    libraryJob = std::async(std::launch::async,
        [root=catalog.root(), generation=browserGeneration.load(), stop] {
            LibraryJob job{synth1x::host::PatchCatalog(root)};
            job.generation = generation;
            if (stop)
            {
                try
                {
                    const auto result = synth1x::host::LibraryUrlCache(root).refresh(
                        [&](const auto& source, const auto& headers) {
                            return fetchLibraryUrl(source, headers, *stop);
                        }, *stop);
                    if (stop->load())
                        job.status = "URL refresh cancelled.";
                    else if (result.updated || result.unchanged || result.failed)
                    {
                        job.status = "URLs: " + std::to_string(result.updated) + " updated, " +
                            std::to_string(result.unchanged) + " unchanged, " + std::to_string(result.failed) + " failed.";
                        if (result.failed) job.status += " " + result.firstError;
                    }
                }
                catch (const std::exception& e)
                {
                    job.status = e.what();
                }
            }
            job.catalog.reload(job.error);
            return job;
        });
    activeDownload = std::move(stop);
    libraryOperation = synth1x::editor::LibraryOperation::scan;
    browserStatus = refreshUrls && !catalog.urlSources().empty() ? "Checking URLs for updates..." : "";
    refreshBrowser();
}

void Synth1X::showUnlinkMenu(IControl* caller)
{
    if (libraryJob.valid() || catalog.urlSources().empty()) return;
    const std::weak_ptr<int> lifetime = dialogLifetime;
    presetMenu = std::make_unique<IPopupMenu>("Unlink URL");
    for (const auto& source : catalog.urlSources())
    {
        const auto name = synth1x::host::libraryPathUtf8(source.filename);
        auto* actions = new IPopupMenu();
        presetMenu->AddItem(name.c_str(), actions);
        actions->AddItem("Keep file");
        actions->SetFunction([this, lifetime, source](IPopupMenu* menu) {
            if (!lifetime.expired() && menu->GetChosenItemIdx() == 0)
                unlinkUrl(source, false);
        });
        auto* confirm = new IPopupMenu();
        actions->AddItem("Delete file...", confirm);
        confirm->AddItem(("Delete " + name).c_str());
        confirm->SetFunction([this, lifetime, source](IPopupMenu* menu) {
            if (!lifetime.expired() && menu->GetChosenItemIdx() == 0)
                unlinkUrl(source, true);
        });
    }
    showScrollableLibraryMenu(caller, caller->GetRECT());
}

void Synth1X::unlinkUrl(const synth1x::host::LibraryUrlSource& source, bool deleteFile)
{
    if (libraryJob.valid()) return;
    libraryJob = std::async(std::launch::async,
        [root=catalog.root(), generation=browserGeneration.load(), source, deleteFile] {
            LibraryJob job{synth1x::host::PatchCatalog(root)};
            job.generation = generation;
            synth1x::host::LibraryUrlCache(root).unlink(source, deleteFile);
            job.status = deleteFile ? "URL unlinked and cache removed." : "URL unlinked. Local file kept.";
            job.catalog.reload(job.error);
            return job;
        });
    libraryOperation = synth1x::editor::LibraryOperation::scan;
    browserStatus = "Unlinking URL...";
    refreshBrowser();
}

#ifndef OS_IOS
void Synth1X::promptForLibraryUrl()
{
    auto* ui = GetUI();
    if (!ui) return;
    showPage(synth1x::editor::editorLibraryView);
    auto* button = ui->GetControlWithTag(addTag);
    button->As<LibraryInputControl>()->beginInput(IRECT(20,136,1260,172), urlHint, 8192,
        [this](const char* text) { if (text) addFromUrl(text); });
}
#endif

void Synth1X::addFromUrl(const std::string& text)
{
    if (text.empty() || text == urlHint || !GetUI()) return;
    try
    {
        auto source = synth1x::host::parseLibraryUrl(text);
#ifdef OS_IOS
        // The native URL prompt already has an explicit Download action.
        startDownload(std::move(source));
#else
        // The SDK also commits text when clicking outside the field. Always
        // confirm before contacting a server and keep query strings private.
        const auto origin = source.url.substr(0, source.url.find('/', 8));
        const auto message = "Download " + synth1x::host::libraryPathUtf8(source.filename) +
                             " from " + origin + " and add it to the library?\n\n"
                             "The full link is saved locally in plain text for Refresh. Avoid private tokens.";
        const std::weak_ptr<int> lifetime = dialogLifetime;
        GetUI()->ShowMessageBox(message.c_str(), "Add from URL", kMB_YESNO,
            [this, lifetime, source=std::move(source)](EMsgBoxResult result) mutable {
                if (!lifetime.expired() && result == kYES)
                    startDownload(std::move(source));
            });
#endif
    }
    catch (const std::exception& e)
    {
        browserStatus = e.what();
        refreshBrowser();
        GetUI()->ShowMessageBox(browserStatus.c_str(), "Add from URL", kMB_OK);
    }
}

void Synth1X::startDownload(synth1x::host::LibraryUrl source)
{
    if (libraryJob.valid())
    {
        browserStatus = "Please wait for the current library operation.";
        refreshBrowser();
        return;
    }
    const auto generation = browserGeneration.load();
    auto stop = std::make_shared<std::atomic<bool>>(false);
    libraryJob = std::async(std::launch::async,
        [source=std::move(source), stop, generation, root=catalog.root()] {
            LibraryJob job{synth1x::host::PatchCatalog(root)};
            job.generation = generation;
            try
            {
                auto response = fetchLibraryUrl(source, {}, *stop);
                if (!stop->load())
                    job.downloaded = std::make_unique<synth1x::host::DownloadedLibraryFile>(
                        source, std::move(response.bytes), std::move(response.validators));
            }
            catch (const std::exception& e)
            {
                job.error = e.what();
            }
            return job;
        });
    activeDownload = std::move(stop);
    libraryOperation = synth1x::editor::LibraryOperation::download;
    browserStatus = "Downloading sound file...";
    showPage(synth1x::editor::editorLibraryView);
    refreshBrowser();
}

void Synth1X::cancelDownload()
{
    catalogReloadPending = false;
    if (activeDownload) activeDownload->store(true);
}

void Synth1X::importBanks(std::vector<std::string> paths)
{
    startImport([paths=std::move(paths)]() mutable { return std::move(paths); });
}

void Synth1X::startImport(std::function<std::vector<std::string>()> readFiles,
                          std::unique_ptr<synth1x::host::DownloadedLibraryFile> download)
{
    if (libraryJob.valid())
    {
        browserStatus = "Please wait for the current library operation.";
        refreshBrowser();
        return;
    }
    importPrompt = std::make_shared<ImportPrompt>();
    auto prompt = importPrompt;
    auto root = catalog.root();
    auto generation = browserGeneration.load();
    libraryJob = std::async(
        std::launch::async,
        [root, readFiles=std::move(readFiles), prompt, generation, download=std::move(download)]() mutable
        {
            // Release temporary files on the worker, including on failure.
            auto selection = std::move(readFiles);
            LibraryJob job{synth1x::host::PatchCatalog(root)};
            job.generation = generation;
            job.catalog.registerBatch(
                selection ? selection() : std::vector<std::string>{},
                [prompt](const auto &destination)
                {
                    std::unique_lock lock(prompt->mutex);
                    if (!prompt->alive)
                        return synth1x::host::ConflictChoice{synth1x::host::FileConflict::skip, true};
                    prompt->path = destination;
                    prompt->pending = true;
                    prompt->answered = false;
                    prompt->changed.wait(lock, [&] { return prompt->answered || !prompt->alive; });
                    return prompt->alive
                               ? prompt->choice
                               : synth1x::host::ConflictChoice{synth1x::host::FileConflict::skip, true};
                },
                job.imported, download.get());
            return job;
        });
    libraryOperation=synth1x::editor::LibraryOperation::addSounds;
    browserStatus = "Registering sounds...";
    showPage(synth1x::editor::editorLibraryView);
    refreshBrowser();
}
void Synth1X::showImportMenu(IControl *caller)
{
    enum Action { files, folder, url, unlink, showAll, reveal, choose };
    presetMenu = std::make_unique<IPopupMenu>("Add sounds");
    const auto add = [this](const char* label, Action action) {
        presetMenu->AddItem(new IPopupMenu::Item(label, 0, action));
    };
    add("Add files...", files);
    add("Add folder...", folder);
    add("Add from URL...", url);
    if (!catalog.urlSources().empty()) add("Unlink URL...", unlink);
    add("Show all sounds", showAll);
#ifndef OS_IOS
    add("Open library folder", reveal);
    add("Choose library folder...", choose);
#endif
    const std::weak_ptr<int> lifetime = dialogLifetime;
    presetMenu->SetFunction(
        [this, lifetime](IPopupMenu *menu)
        {
            if (lifetime.expired() || !menu->GetChosenItem()) return;
            const int action = menu->GetChosenItem()->GetTag();
            if (action == unlink)
                unlinkMenuPending = true;
            else if (action == files || action == folder)
                promptForImport(action == folder);
            else if (action == url)
                promptForLibraryUrl();
            else if (action == showAll)
            {
                libraryFilter = {};
                resultOffset = 0;
                browserStatus.clear();
                refreshBrowser();
            }
#ifndef OS_IOS
            else if (action == choose)
            {
                if (libraryJob.valid())
                    return;
                WDL_String path;
                GetUI()->PromptForDirectory(
                    path,
                    [this, lifetime](const WDL_String &, const WDL_String &chosen)
                    {
                        if (lifetime.expired() || !chosen.GetLength())
                            return;
                        auto root = std::filesystem::path(
                            std::u8string(chosen.Get(), chosen.Get() + chosen.GetLength()));
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
                        // A worker may have started while the panel was open.
                        if (libraryJob.valid())
                        {
                            browserStatus = "Library busy. Please try again.";
                            refreshBrowser();
                            return;
                        }
                        if (macLibrary.choose(root, browserStatus))
#else
                        if (synth1x::host::PresetFiles::configureDirectory(root, browserStatus))
#endif
                        {
                            catalog = synth1x::host::PatchCatalog(root);
                            catalogLoaded = false;
                            libraryFilter = {};
                            selectedPatchId.clear();
                            browserGeneration.fetch_add(1);
                            resultOffset = 0;
                            reloadCatalog();
                        }
                        refreshBrowser();
                    });
            }
            else if (action == reveal)
            {
                try
                {
                    if (catalog.root().empty())
                        throw std::runtime_error("The user library folder is unavailable.");
                    std::filesystem::create_directories(catalog.root());
                    const auto utf8 = catalog.root().u8string();
                    const std::string path(utf8.begin(), utf8.end());
                    WDL_String folder(path.c_str());
                    if (auto *ui = GetUI())
                        if (!ui->RevealPathInExplorerOrFinder(folder))
                            browserStatus = "The library folder could not be opened.";
                }
                catch (const std::exception &e)
                {
                    browserStatus = e.what();
                }
                refreshBrowser();
            }
#endif
        });
    caller->GetUI()->CreatePopupMenu(*caller, *presetMenu, caller->GetRECT());
}

void Synth1X::promptForImport(bool folder)
{
    auto* graphics = GetUI();
    if (!graphics) return;
    const std::weak_ptr<int> lifetime = dialogLifetime;
#ifdef OS_IOS
    pickMobileDocuments(graphics->GetWindow(), folder, [this, lifetime](ReadMobileDocuments selection) {
        if (!lifetime.expired()) startImport(std::move(selection));
    });
#else
    WDL_String file, path;
    const auto accept = [this, lifetime, folder](const WDL_String& file, const WDL_String& path) {
        const auto& chosen = folder ? path : file;
        if (!lifetime.expired() && chosen.GetLength())
            importBanks({chosen.Get()});
    };
    if (folder)
        graphics->PromptForDirectory(path, accept);
    else
        graphics->PromptForFile(file, path, EFileAction::Open, importTypes, accept);
#endif
}

void Synth1X::savePreset(PresetAction action)
{
    auto* ui = GetUI();
    if (!ui) return;
    if (libraryJob.valid())
    {
        browserStatus = "Please wait for the current library operation.";
        refreshBrowser();
        return;
    }
    const auto* selected = catalog.findPatch(selectedPatchId);
    if (action == PresetAction::save && selected && !selected->archiveEntry.empty()) return;
    if (action == PresetAction::rename)
    {
        if (selected && catalog.canRename(*selected)) promptForRename(*selected);
        return;
    }
    if (action == PresetAction::save && selected && catalog.canRename(*selected))
    {
        if (synth1x::host::isXmlPatchFile(selected->file))
        {
            writePreset(selected->file, true, selected);
            return;
        }
        // Only Synth1X text files can be converted in place. A refresh may
        // have put a different file under the same library ID since loading.
        if (synth1x::host::libraryExtension(selected->file) == ".sy1" &&
            synth1x::isContinuousPatch(selected->patch.text))
        {
            bool matches;
            {
                std::lock_guard lock(sessionMutex);
                matches = !stateRestored.load() && processor.loadedPatchMatches(selected->patch.text);
            }
            if (matches)
            {
                auto destination = selected->file;
                destination.replace_extension(synth1x::presetExtension);
                writePreset(destination, true, selected);
                return;
            }
        }
    }

    const std::weak_ptr<int> lifetime = dialogLifetime;
    const auto generation = browserGeneration.load();
    const auto filename = synth1x::editor::suggestedPresetName(currentPatch) + synth1x::presetExtension;
    // Export the sound as it was when the user opened the picker. Leave
    // selection, A/B slots and the edit baseline alone, even after a switch.
    std::optional<std::string> exportText;
    if (action == PresetAction::exportCopy)
    {
        try
        {
            exportText = presetText(currentPatch, generation, nullptr);
        }
        catch (const std::exception& e)
        {
            browserStatus = e.what();
            refreshBrowser();
            return;
        }
    }
#ifdef OS_IOS
    if (exportText)
    {
        exportMobileDocument(ui->GetWindow(), filename, std::move(*exportText),
            [this, lifetime](std::string error) {
                if (lifetime.expired()) return;
                browserStatus = error.empty() ? "Preset exported." : error;
                refreshBrowser();
            });
        return;
    }
    std::string folder;
    if (selected && !selected->file.empty())
    {
        std::error_code error;
        const auto relative = std::filesystem::relative(selected->file, catalog.root(), error);
        if (!error) folder = synth1x::host::libraryPathUtf8(relative.parent_path());
    }
    promptForMobileSave(folder);
#else
    const auto root = exportText ? std::string{} : synth1x::host::libraryPathUtf8(catalog.root());
    WDL_String file(filename.c_str()), path(root.c_str());
    ui->PromptForFile(file, path, EFileAction::Save, saveType,
        [this, lifetime, generation, exportText](const WDL_String& chosen, const WDL_String&) {
            if (lifetime.expired() || !chosen.GetLength()) return;
            if (!exportText && generation != browserGeneration.load())
            {
                browserStatus = "Sound changed. Choose Save again.";
                refreshBrowser();
                return;
            }
            std::filesystem::path destination(std::u8string(chosen.Get(), chosen.Get() + chosen.GetLength()));
            const auto picked = synth1x::host::libraryPathUtf8(destination.filename());
            const auto saveName = synth1x::editor::presetSaveFilename(picked);
            if (saveName.empty())
            {
                browserStatus = "Enter a valid preset name.";
                refreshBrowser();
                return;
            }
            // Recheck collisions whenever the picker confirmed a different path.
            bool confirm = saveName != picked;
            if (confirm)
                destination.replace_filename(std::u8string(saveName.begin(), saveName.end()));
#if defined(SYNTH1X_AUV3_BUILD) && defined(OS_MAC)
            // The sandbox may grant export access to only the exact file
            // selected in AppKit. Let the user confirm the corrected name.
            if (confirm && exportText)
            {
                WDL_String corrected(saveName.c_str()), folder(synth1x::host::libraryPathUtf8(destination.parent_path()).c_str());
                GetUI()->PromptForFile(corrected, folder, EFileAction::Save, saveType,
                    [this, lifetime, exportText](const WDL_String& exact, const WDL_String&) {
                        if (lifetime.expired() || !exact.GetLength()) return;
                        const std::filesystem::path file(std::u8string(exact.Get(), exact.Get() + exact.GetLength()));
                        const auto name = synth1x::host::libraryPathUtf8(file.filename());
                        if (!name.empty() && synth1x::editor::presetSaveFilename(name) == name)
                            writePreset(file, false, nullptr, exportText);
                        else
                        {
                            browserStatus = "Enter a valid preset name with the .sy1x.xml suffix.";
                            refreshBrowser();
                        }
                    });
                return;
            }
#elif defined(OS_LINUX)
            // The pinned GTK file chooser does not enable overwrite confirmation.
            confirm = true;
#endif
            writePreset(destination, confirm, nullptr, exportText);
        });
#endif
}

std::string Synth1X::presetText(const std::string& name, uint64_t generation,
                               synth1x::host::PresetBrowserState* snapshot)
{
    std::string source;
    {
        std::lock_guard lock(sessionMutex);
        if (stateRestored.load() || generation != browserGeneration.load())
            throw std::runtime_error("Session changed. Try again.");
        source = processor.savePatch();
        if (snapshot) snapshot->capture(processor);
    }
    auto patch = synth1x::parseContinuousPatch(source);
    patch.name = name;
    // iOS exports directly to Files, bypassing the library write validator.
    auto xml = synth1x::formatXmlPatch(patch);
    if (name.size() > synth1x::host::PatchLibrary::maximumNameBytes ||
        xml.size() > synth1x::host::PatchLibrary::maximumPatchBytes)
        throw std::runtime_error("The XML preset exceeds the library size limits.");
    return xml;
}

void Synth1X::writePreset(const std::filesystem::path& destination, bool confirm,
                         const synth1x::host::CatalogPatch* source, std::optional<std::string> exportText)
{
    const auto generation = browserGeneration.load();
    const auto root = catalog.root();
    const auto title = source ? currentPatch : std::string{};
    // The picker, confirmation and worker can each outlive the catalog entry.
    const auto original = source ? std::make_shared<const synth1x::host::CatalogPatch>(*source) : nullptr;
    const bool converting = original && original->file != destination;
    std::error_code error;
    if (original && !std::filesystem::is_regular_file(std::filesystem::symlink_status(original->file, error)))
    {
        savePreset(PresetAction::saveAs);
        return;
    }
    const bool replace = (original && !converting) || std::filesystem::exists(destination, error);
    if (error)
    {
        browserStatus = error.message();
        refreshBrowser();
        return;
    }
    auto save = [this, root, destination, title, generation, replace, exportText, original]
    {
        // A non-modal picker can outlive the start of another library job.
        if (libraryJob.valid())
        {
            browserStatus = "Library busy. Please try again.";
            refreshBrowser();
            return;
        }
        try
        {
            if (root != catalog.root())
                throw std::runtime_error("Library changed. Try again.");
            if (exportText)
            {
                libraryJob = std::async(std::launch::async, [root, destination, text = *exportText, replace] {
                    LibraryJob job;
                    synth1x::host::PresetFiles(root).exportCopy(destination, text, replace, job.error);
                    return job;
                });
                libraryOperation = synth1x::editor::LibraryOperation::exportSound;
                browserStatus = "Exporting preset...";
                refreshBrowser();
                return;
            }
            const auto name = title.empty() ? synth1x::host::libraryPathUtf8(synth1x::host::libraryStem(destination)) : title;
            synth1x::host::PresetBrowserState snapshot;
            const auto text = presetText(name, generation, &snapshot);
            const auto relative = std::filesystem::weakly_canonical(destination)
                                      .lexically_relative(std::filesystem::weakly_canonical(root));
            libraryJob = std::async(std::launch::async,
                                    [root, relative, text, name, snapshot, generation, replace, original]
                                    {
                                        LibraryJob job{synth1x::host::PatchCatalog(root)};
                                        job.generation = generation;
                                        job.savedName = name;
                                        job.savedBaseline = snapshot.baseline;
                                        if (original)
                                        {
                                            if (job.catalog.saveLocalPatch(*original, text, job.savedId, job.error) &&
                                                job.savedId != original->id)
                                                job.replacedId = original->id;
                                        }
                                        else
                                            job.catalog.saveFile(relative, text, replace, job.savedId, job.error);
                                        return job;
                                    });
            libraryOperation = synth1x::editor::LibraryOperation::saveSound;
            browserStatus = "Saving preset...";
            refreshBrowser();
        }
        catch (const std::exception &e)
        {
            browserStatus = e.what();
            refreshBrowser();
        }
    };
    if (converting && replace)
    {
        browserStatus = "The .sy1x.xml file already exists. Use Save as.";
        refreshBrowser();
        return;
    }
    if (converting || (confirm && replace))
    {
        const std::weak_ptr<int> lifetime = dialogLifetime;
        const auto message = converting
            ? "Convert " + synth1x::host::libraryPathUtf8(original->file.filename()) + " to " +
              synth1x::host::libraryPathUtf8(destination.filename()) +
              "?\n\nThis saves your edits and removes the old .sy1 file. Use Save as... to keep both."
            : "Replace the existing preset file " + synth1x::host::libraryPathUtf8(destination.filename()) + "?";
#ifdef OS_IOS
        confirmMobileReplace(GetUI()->GetWindow(), message, [save, lifetime] {
            if (!lifetime.expired()) save();
        });
#else
        GetUI()->ShowMessageBox(message.c_str(), exportText ? "Export preset" : "Save preset",
                                kMB_YESNO,
                                [save, lifetime](EMsgBoxResult result)
                                {
                                    if (!lifetime.expired() && result == kYES)
                                        save();
                                });
#endif
    }
    else
        save();
}

void Synth1X::promptForRename(const synth1x::host::CatalogPatch& selected)
{
    auto* ui = GetUI();
    if (!ui) return;
    releaseComputerNotes();
    const std::weak_ptr<int> lifetime = dialogLifetime;
    const auto generation = browserGeneration.load();
    const auto original = std::make_shared<const synth1x::host::CatalogPatch>(selected);
    auto submit = [this, lifetime, generation, original](const char* input) {
        if (lifetime.expired() || !GetUI() || !input) return;
        const std::string name(synth1x::editor::presetNameStem(input));
        const auto destination = original->renamedFile(name);
        if (destination.empty())
        {
            browserStatus = "Enter a valid sound name without a folder.";
            refreshBrowser();
            return;
        }
        if (name == original->patch.name && destination == original->file) return;
#ifdef OS_IOS
        startRename(*original, name, generation);
#else
        // Clicking outside an SDK text field also commits it.
        const auto filename = synth1x::host::libraryPathUtf8(destination.filename());
        auto message = destination == original->file
            ? "Change the patch name in " + filename + " to " + name + "?"
            : "Rename " + synth1x::host::libraryPathUtf8(original->file.filename()) + " to " + filename +
              " and update the patch name?";
        message += "\n\nUnsaved edits will stay unsaved.";
        GetUI()->ShowMessageBox(message.c_str(), "Rename preset", kMB_YESNO,
            [this, lifetime, original, name, generation](EMsgBoxResult result) {
                if (!lifetime.expired() && result == kYES) startRename(*original, name, generation);
            });
#endif
    };
#ifdef OS_IOS
    promptMobileRename(ui->GetWindow(), selected.patch.name, submit);
#else
    auto* title = ui->GetControlWithTag(presetTag);
    auto* button = ui->GetControlWithTag(saveTag);
    if (title && button)
        button->As<LibraryInputControl>()->beginInput(title->GetRECT().GetFromTop(26),
                                                      selected.patch.name.c_str(), 255, submit);
#endif
}

void Synth1X::startRename(const synth1x::host::CatalogPatch& original, const std::string& name, uint64_t generation)
{
    if (libraryJob.valid() || stateRestored.load() || generation != browserGeneration.load() ||
        selectedPatchId != original.id || !catalog.canRename(original))
    {
        browserStatus = "Library or sound changed. Choose Rename again.";
        refreshBrowser();
        return;
    }
    try
    {
        libraryJob = std::async(std::launch::async, [root = catalog.root(), generation, original, name] {
            LibraryJob job{synth1x::host::PatchCatalog(root)};
            job.generation = generation;
            job.replacedId = original.id;
            job.savedName = name;
            job.catalog.renamePatch(original, name, job.savedId, job.error);
            return job;
        });
        libraryOperation = synth1x::editor::LibraryOperation::renameSound;
        browserStatus = "Renaming preset...";
    }
    catch (const std::exception& e) { browserStatus = e.what(); }
    refreshBrowser();
}

void Synth1X::showSaveMenu(IControl* caller)
{
    presetMenu = std::make_unique<IPopupMenu>("Save preset");
    const auto add = [this](const char* label, PresetAction action, bool enabled = true) {
        presetMenu->AddItem(new IPopupMenu::Item(label, enabled ? 0 : IPopupMenu::Item::kDisabled,
                                                 static_cast<int>(action)));
    };
    const auto* selected = catalog.findPatch(selectedPatchId);
    add("Save", PresetAction::save, !selected || selected->archiveEntry.empty());
    add("Save as...", PresetAction::saveAs);
    add("Export...", PresetAction::exportCopy);
    add("Rename...", PresetAction::rename, selected && catalog.canRename(*selected));
    const std::weak_ptr<int> lifetime = dialogLifetime;
    presetMenu->SetFunction([this, lifetime](IPopupMenu* menu) {
        if (!lifetime.expired() && menu->GetChosenItem())
            savePreset(static_cast<PresetAction>(menu->GetChosenItem()->GetTag()));
    });
    caller->GetUI()->CreatePopupMenu(*caller, *presetMenu, caller->GetRECT());
}
