#include "PatchCatalog.h"
#include "LibraryCapacity.h"
#include "LibraryValidation.h"
#include "LibraryFiles.h"
#include "ProcessorBridge.h"
#include "PatchTagInference.h"
#include "SettingsWriteLock.h"
#include "patch/PatchFormat.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace synth1x::host {
namespace {
namespace fs = std::filesystem;
std::string utf8(const fs::path& p) { const auto s=p.u8string();return {s.begin(),s.end()}; }
std::string portablePath(const fs::path& path) {
    const auto text=path.generic_u8string();return {text.begin(),text.end()};
}
std::string filterPath(std::string path) {
#ifdef _WIN32
    // Read bank selections saved before portable directory bank IDs.
    std::replace(path.begin(),path.end(),'\\','/');
#endif
    return path;
}
std::string lower(std::string s) {
    for(auto& c:s)if(static_cast<unsigned char>(c)<128)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string read(const fs::path& path, std::size_t limit) {
    if(!fs::is_regular_file(fs::symlink_status(path)))throw std::runtime_error("A library file is missing or is not a regular file.");
    const auto size=fs::file_size(path);
    if(size>limit)throw std::runtime_error("A library file exceeds the size limit.");
    std::string text(static_cast<std::size_t>(size),'\0');std::ifstream in(path,std::ios::binary);
    if(!in.read(text.data(),static_cast<std::streamsize>(size)) || in.peek()!=std::char_traits<char>::eof())throw std::runtime_error("A library file could not be read completely.");
    return text;
}
void write(const fs::path& path, const std::string& text) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(text.data(),static_cast<std::streamsize>(text.size()));out.close();
    if(!out)throw std::runtime_error("The library could not be saved. Check the folder permissions and free space.");
}
void replaceText(const fs::path& path,const std::string& text) {
    auto temporary=path;temporary+=".tmp-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    try {
        write(temporary,text);
#ifdef _WIN32
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("The library metadata could not be replaced.");
#else
        fs::rename(temporary,path);
#endif
    } catch(...) {std::error_code ignored;fs::remove(temporary,ignored);throw;}
}
fs::path metadataKey(const std::string& id) {
    if(id.starts_with("bank-")){auto key=id;std::replace(key.begin(),key.end(),'/', '_');return key;}
    const char* hex="0123456789abcdef";std::string key;for(unsigned char c:id){key+=hex[c>>4];key+=hex[c&15];}
    fs::path path="files";while(key.size()>100){path/=key.substr(0,100);key.erase(0,100);}return path/key;
}
fs::path favorites(const fs::path& root,const std::string& id) {auto path=root/"favorites"/metadataKey(id);path+=".fav";return path;}
fs::path tagPath(const fs::path& root,const std::string& id) {auto path=root/"tags"/metadataKey(id);path+=".tags";return path;}
struct TagOverrides {std::vector<std::string> manual,hidden;};
constexpr char tagOverridesHeader[] = "tag overrides v1\n";
TagOverrides overridesAt(const fs::path& root,const std::string& id) {
    if(root.empty() || !fs::exists(tagPath(root,id)))return {};
    const auto text=read(tagPath(root,id),16384);
    if(!text.starts_with(tagOverridesHeader) && !text.starts_with("Synth2 tag overrides v1\n") &&
       !text.starts_with("Synth1X tag overrides v1\n"))
        return {PatchCatalog::splitTags(text),{}};
    std::istringstream in(text.substr(text.find('\n')+1));std::string manual,hidden,extra;
    if(!std::getline(in,manual) || !std::getline(in,hidden) || std::getline(in,extra))
        throw std::runtime_error("Invalid library tag overrides");
    return {PatchCatalog::splitTags(manual),PatchCatalog::splitTags(hidden)};
}
void requireCurrentSource(const CatalogPatch& patch)
{
    if (patch.file.empty()) return; // Managed bank record.
    if (!fs::is_regular_file(fs::symlink_status(patch.file)))
        throw std::runtime_error("This patch has moved. Refresh the library.");
    // A rename can leave the old name available for a different preset.
    if (libraryFileKind(patch.file) == LibraryFileKind::patch &&
        !patch.matchesFile(read(patch.file, PatchLibrary::maximumPatchBytes)))
        throw std::runtime_error("This patch has changed. Refresh the library.");
}
template<class Edit>
void updateOverrides(const fs::path& root, CatalogPatch& patch, Edit edit) {
    // Other instances can edit either field of this sidecar between scans.
    const SettingsWriteLock libraryLock(root, ".library.lock");
    const SettingsWriteLock lock(root / "tags");
    requireCurrentSource(patch);
    auto tags = overridesAt(root, patch.id);
    edit(tags);
    const auto path = tagPath(root, patch.id);
    fs::create_directories(path.parent_path());
    if (tags.manual.empty() && tags.hidden.empty()) fs::remove(path);
    else replaceText(path, tagOverridesHeader + PatchCatalog::tagText(tags.manual) + "\n" +
                           PatchCatalog::tagText(tags.hidden) + "\n");
    patch.tags = std::move(tags.manual);
    patch.hiddenTags = std::move(tags.hidden);
}
void requireRoot(const fs::path& root) {
    if(root.empty())throw std::runtime_error("The user library folder is unavailable.");
}
fs::path programPath(const fs::path& root, int number)
{
    requireRoot(root);
    if (number < 0 || number >= PatchCatalog::programCount)
        throw std::runtime_error("Choose a Program Change number from 0 to 127.");
    return root / "programs" / (std::to_string(number) + ".pc");
}
std::string programId(const fs::path& path)
{
    return fs::exists(path) ? read(path, 32768) : std::string{};
}
// A folder selected earlier may have been replaced by a symlink while the
// confirmation dialog was open. Check metadata parents as well as the preset.
void requireLocalPath(const fs::path& root, const fs::path& file)
{
    const auto relative = file.lexically_relative(root);
    auto path = root;
    if (relative.empty())
        throw std::runtime_error("The preset is outside the library.");
    for (const auto& component : relative) {
        path /= component;
        if (component == ".." || component == "." || fs::is_symlink(fs::symlink_status(path)))
            throw std::runtime_error("Cannot replace a linked or moved library file.");
    }
}

// Keep originals until a fresh catalog can open the saved sound. Backups have
// no extensions, so even a scan of a nested bank cannot pick them up.
struct PatchFileChange
{
    fs::path path;
    std::optional<std::string> before, after;
    fs::path backup{};
    bool written = false;

    void apply(const fs::path& staging, std::size_t index)
    {
        if (before) {
            auto target = staging / std::to_string(index);
            // An in-place replacement must stay readable until the atomic write.
            if (after) fs::copy_file(path, target);
            else fs::rename(path, target);
            backup = std::move(target);
            if (read(backup, before->size()) != *before)
                throw std::runtime_error("The library changed. Refresh and try again.");
        }
        if (after) {
            std::string error;
            if (!writeLibraryFile(path, *after, before.has_value(), error)) throw std::runtime_error(error);
            written = true;
        }
    }

    bool restore() const
    {
        try {
            if (before && after && !written) return true; // The original never moved.
            if (written && fs::exists(fs::symlink_status(path))) {
                if (read(path, after->size()) != *after) return false;
                fs::remove(path);
            }
            if (!backup.empty()) {
                if (fs::exists(fs::symlink_status(path))) return false;
                fs::rename(backup, path);
            }
            return true;
        } catch (...) { return false; }
    }
};

std::vector<PatchTagSuggestion> readTagSuggestions(std::istream& input)
{
    std::size_t count;
    if(!(input>>count) || count>64)throw std::runtime_error("Invalid tag cache suggestions");
    std::vector<PatchTagSuggestion> result;
    for(std::size_t i=0;i<count;++i) {
        PatchTagSuggestion suggestion;std::size_t reasons;
        if(!(input>>std::quoted(suggestion.tag)>>reasons) || suggestion.tag.empty()
            || suggestion.tag.size()>128 || reasons==0 || reasons>64)
            throw std::runtime_error("Invalid tag cache suggestion");
        for(std::size_t r=0;r<reasons;++r) {
            PatchTagReason reason;
            if(!(input>>std::quoted(reason.rule)>>std::quoted(reason.detail)) || reason.rule.empty()
                || reason.rule.size()>128 || reason.detail.empty() || reason.detail.size()>512)
                throw std::runtime_error("Invalid tag cache reason");
            suggestion.reasons.push_back(std::move(reason));
        }
        result.push_back(std::move(suggestion));
    }
    return result;
}
void writeTagSuggestions(std::ostream& output,const std::vector<PatchTagSuggestion>& suggestions)
{
    output<<suggestions.size();
    for(const auto& suggestion:suggestions) {
        output<<' '<<std::quoted(suggestion.tag)<<' '<<suggestion.reasons.size();
        for(const auto& reason:suggestion.reasons)output<<' '<<std::quoted(reason.rule)<<' '<<std::quoted(reason.detail);
    }
}
}

std::vector<std::string> CatalogPatch::visibleAutomaticTags() const {
    std::vector<std::string> result;
    for(const auto& suggestion:automaticTags) {
        const auto& tag=suggestion.tag;
        const auto matches=[&](const auto& other){return lower(other)==lower(tag);};
        if(std::none_of(tags.begin(),tags.end(),matches) && std::none_of(hiddenTags.begin(),hiddenTags.end(),matches))result.push_back(tag);
    }
    return result;
}
std::string CatalogPatch::automaticTagExplanation(std::string_view tag) const {
    const auto visible=visibleAutomaticTags();
    if(std::none_of(visible.begin(),visible.end(),[&](const auto& label){return lower(label)==lower(std::string(tag));}))return {};
    const auto found=std::find_if(automaticTags.begin(),automaticTags.end(),
        [&](const auto& suggestion){return lower(suggestion.tag)==lower(std::string(tag));});
    if(found==automaticTags.end())return {};
    std::string result="Automatic tag: "+found->tag+".";
    for(const auto& reason:found->reasons)result+=" "+reason.detail;
    return result;
}
std::vector<std::string> CatalogPatch::allTags() const {
    auto result=tags;const auto inferred=visibleAutomaticTags();result.insert(result.end(),inferred.begin(),inferred.end());return result;
}

std::filesystem::path PatchCatalog::userDirectory() {
    try{return PresetFiles::configuredDirectory();}catch(const std::exception&){return {};}
}
std::vector<std::string> PatchCatalog::splitTags(const std::string& text) {
    std::istringstream input(text);std::vector<std::string> tags;std::unordered_set<std::string> seen;
    for(std::string tag;std::getline(input,tag,',');) {
        const auto begin=tag.find_first_not_of(" \t\r\n");if(begin==std::string::npos)continue;
        tag=tag.substr(begin,tag.find_last_not_of(" \t\r\n")-begin+1);
        if(tag.size()>128 || tag.find_first_of("\r\n")!=std::string::npos || tags.size()>=32)throw std::runtime_error("Use up to 32 comma-separated tags, each up to 128 UTF-8 bytes.");
        if(seen.insert(lower(tag)).second)tags.push_back(std::move(tag));
    }
    return tags;
}
std::string PatchCatalog::tagText(const std::vector<std::string>& tags) {
    std::string result;for(const auto& tag:tags){if(!result.empty())result+=", ";result+=tag;}return result;
}

bool PatchCatalog::reload(std::string& error) {
    try {
        std::vector<CatalogPatch> next;
        LibrarySize used;
        std::string skipped;
        TagCacheStats stats;
        if(!directory.empty() && fs::is_directory(fs::symlink_status(directory/"banks"))) {
            std::vector<fs::path> banks;
            for(const auto& bank:fs::directory_iterator(directory/"banks"))
                if(PresetFiles::isManagedBank(directory,bank.path()))banks.push_back(bank.path());
            std::sort(banks.begin(),banks.end());
            for(const auto& bank:banks) {
                const auto bankId=utf8(bank.filename()), bankName=read(bank/"name",16384);
                std::vector<fs::path> patches;
                for(const auto& file:fs::directory_iterator(bank))
                    if(PresetFiles::isManagedPatch(directory,file.path()))patches.push_back(file.path());
                std::sort(patches.begin(),patches.end());
                for(const auto& file:patches) {
                    const auto key=utf8(file.stem());
                    if(key.empty() || key.size()>std::to_string(PatchLibrary::maximumPatches-1).size() || key.find_first_not_of("0123456789")!=std::string::npos)continue;
                    const auto ordinal=std::stoi(key);if(ordinal>=static_cast<int>(PatchLibrary::maximumPatches))continue;
                    auto text=read(file,PatchLibrary::maximumPatchBytes);
                    if(text.empty())throw std::runtime_error("The library contains an empty patch.");
                    if (!used.include({1, text.size()})) {
                        if (skipped.empty()) skipped = "Library limit reached. Skipped " + bankId + "/" + key;
                        continue;
                    }
                    const auto id=bankId+"/"+key;
                    next.push_back({id,bankId,bankName,{read(bank/(key+".name"),16384),std::move(text)},ordinal,false,{}});
                }
            }
        }
        if(!directory.empty()) {
            PresetFiles files(directory,settings);if(!files.scan(error,false,&stats.reusedArchives,used))return false;
            if (skipped.empty()) skipped = files.scanWarning();
            for(const auto& item:files.entries()) {
                auto relative=item.file.lexically_relative(files.directory());
                // Archive entries and loose files share one directory-bank hierarchy.
                // Sound IDs, original entry names and source program ordinals stay intact.
                auto bankId=portablePath(relative.parent_path());
                if(isLibraryArchive(libraryFileKind(relative))) {
                    bankId=portablePath(relative);
                    auto entry=item.archiveEntry;
                    std::replace(entry.begin(),entry.end(),'\\','/');
                    const auto slash=entry.find_last_of('/');
                    if(slash!=std::string::npos && slash>0)bankId+="/"+entry.substr(0,slash);
                }
                if(bankId.empty())bankId=".";
                const auto bankName=bankId=="." ? "Library root" : bankId;
                // Keep the file reader byte-exact. Only the playable catalog and
                // processor states need the compact, resolved version 200 text.
                auto text = item.error.empty() && isXmlPatch(item.text)
                    ? formatContinuousPatch(parseXmlPatch(item.text)) : item.text;
                next.push_back({item.id,bankId,bankName,{item.name,std::move(text),item.archiveEntry},item.program,false,{},item.file,item.archiveEntry,item.error,item.location});
                if (item.archiveEntry.empty() && isXmlPatchFile(item.file))
                    next.back().xmlDigest = libraryDigest(item.text);
            }
        }
        // Cache exact source text to detect even same-size/same-timestamp edits.
        // The cache is bounded and disposable; user overrides live separately.
        const auto cachePath=directory/".tags.cache";
        const std::string cacheHeader="tag cache "+std::to_string(patchTagCacheVersion)+"\n";
        constexpr std::size_t cacheLimit=64*1024*1024;
        struct CachedTags {std::string source,error;std::vector<PatchTagSuggestion> tags;};
        std::map<std::string,CachedTags> cached;
        std::string oldCache;
        try {
            oldCache=read(cachePath,cacheLimit);
            if(oldCache.starts_with(cacheHeader)) {
                std::istringstream in(oldCache.substr(cacheHeader.size()));
                for(std::string id,source,problem;in>>std::ws && !in.eof();) {
                    if(cached.size()>=maximumCatalogPatches || !(in>>std::quoted(id)>>std::quoted(source)>>std::quoted(problem)))
                        throw std::runtime_error("Invalid tag cache");
                    if(id.size()>32768 || source.size()>PatchLibrary::maximumPatchBytes || problem.size()>16384)
                        throw std::runtime_error("Invalid tag cache record");
                    auto tags=readTagSuggestions(in);
                    cached.emplace(std::move(id),CachedTags{std::move(source),std::move(problem),std::move(tags)});
                }
            }
        }catch(...) {cached.clear();}
        // Metadata is sparse: discover override files once rather than issuing
        // multiple filesystem queries for every sound in a large archive.
        const auto metadataPathKey=[](const fs::path& path) {
            auto key=utf8(path.lexically_normal());
#ifdef _WIN32
            key=lower(key);
#endif
            return key;
        };
        const auto discoverMetadata=[&](const char* folder,const char* extension) {
            std::unordered_set<std::string> files;
            if(!directory.empty() && fs::is_directory(directory/folder))
                for(const auto& file:fs::recursive_directory_iterator(directory/folder))
                    if(fs::is_regular_file(file.symlink_status()) && lower(file.path().extension().string())==extension)
                        files.insert(metadataPathKey(file.path()));
            return files;
        };
        const auto overrideFiles=discoverMetadata("tags",".tags");
        const auto favoriteFiles=discoverMetadata("favorites",".fav");
        ProcessorBridge scratch;
        std::ostringstream updated;updated<<cacheHeader;
        for(auto& patch:next) {
            patch.favorite=favoriteFiles.contains(metadataPathKey(favorites(directory,patch.id)));
            if(overrideFiles.contains(metadataPathKey(tagPath(directory,patch.id)))) {
                auto overrides=overridesAt(directory,patch.id);
                patch.tags=std::move(overrides.manual);patch.hiddenTags=std::move(overrides.hidden);
            }
            if(!patch.error.empty())continue;
            const auto found=cached.find(patch.id);
            if(found!=cached.end() && found->second.source==patch.patch.text) {
                patch.automaticTags=found->second.tags;patch.error=found->second.error;++stats.reused;
            }else {
                ++stats.rebuilt;
                if (auto resolved = resolveLibraryPatch(scratch, patch.patch.text, patch.error))
                    patch.automaticTags = explainPatchTags(resolved->name, resolved->values);
            }
            std::ostringstream record;
            record<<std::quoted(patch.id)<<' '<<std::quoted(patch.patch.text)<<' '
                  <<std::quoted(patch.error)<<' ';
            writeTagSuggestions(record,patch.automaticTags);record<<'\n';
            const auto bytes=record.str();
            if(static_cast<std::size_t>(updated.tellp())+bytes.size()<=cacheLimit)updated<<bytes;
        }
        // Missing IDs disappear from this snapshot, pruning deleted sources.
        const auto newCache=updated.str();
        if(newCache!=oldCache && !directory.empty()) {
            try {fs::create_directories(directory);replaceText(cachePath,newCache);}catch(...) { /* Read-only libraries still work. */ }
        }
        // A missing or damaged URL list must never prevent offline browsing.
        urls.clear();
        linkedFiles.clear();
        if (!directory.empty()) {
            try {
                urls = LibraryUrlCache(directory, settings).sources();
                const auto root = fs::weakly_canonical(fs::absolute(directory));
                for (const auto& source : urls)
                    linkedFiles.insert(root / source.filename);
            } catch (const std::exception&) { urls.clear(); linkedFiles.clear(); }
        }
        cacheStats=stats;
        warning = std::move(skipped);
        entries.swap(next);error.clear();return true;
    } catch(const std::exception& e) {error=e.what();return false;}
}

void PatchCatalog::updateRegistration(CatalogFilter& filter, const PatchCatalog& previous) const {
    if (!filter.registeredOnly || previous.urls.empty()) return;
    // A registered archive can gain or lose entries without changing its filename.
    const std::unordered_set<std::string> ids(filter.registeredIds.begin(), filter.registeredIds.end());
    std::unordered_set<fs::path> files;
    for (const auto& patch : previous.entries)
        if (ids.contains(patch.id) && previous.linked(patch.file))
            files.insert(patch.file);
    if (files.empty()) return;
    filter.registeredIds.clear();
    for (const auto& patch : entries)
        if (files.contains(patch.file) || ids.contains(patch.id))
            filter.registeredIds.push_back(patch.id);
    if (filter.registeredIds.empty()) filter.registeredOnly = false;
}

bool PatchCatalog::registerFiles(const std::string& path,const ResolveConflict& resolve,PresetImportResult& result) {
    return registerBatch({path},resolve,result);
}

bool PatchCatalog::registerBatch(const std::vector<std::string>& paths,const ResolveConflict& resolve,
                                 PresetImportResult& result, const DownloadedLibraryFile* download) {
    try {
        requireRoot(directory);
        result = {};
        PresetFiles files(directory,settings);
        std::unordered_set<fs::path> registered;
        ConflictChoice choice;
        const ResolveConflict resolveBatch = [&](const auto& destination) {
            if (!choice.applyToAll) choice = resolve(destination);
            return choice;
        };
        LibraryWriteBatch batch;
        for (const auto& path : paths) {
            const fs::path source(std::u8string(path.begin(),path.end()));
            registered.merge(files.copySources(source,resolveBatch,result,batch));
        }
        if (download)
            registered.merge(files.copySources(download->path(),resolveBatch,result,batch,download));
        std::string error;
        batch.unlock();
        result.catalogReady = reload(error);
        if (!result.catalogReady) {
            result.errors.push_back(error);
            return false;
        }
        result.collect(entries, std::move(registered), !warning.empty());
        return result.errors.empty();
    }catch(const std::exception& e){result={};result.errors.push_back(e.what());return false;}
}

bool PatchCatalog::saveFile(const fs::path& relative,const std::string& text,bool replace,std::string& id,std::string& error) {
    try {
        requireRoot(directory);PresetFiles files(directory,settings);if(!files.writePreset(relative,text,replace,id,error))return false;
        return reload(error);
    }catch(const std::exception& e){error=e.what();return false;}
}

bool CatalogPatch::matchesFile(const std::string& bytes) const
{
    return isXmlPatchFile(file) ? xmlDigest == libraryDigest(bytes) : patch.text == bytes;
}

fs::path CatalogPatch::renamedFile(const std::string& name) const
{
    if (file.empty() || !validLibraryName(name)) return {};
    const auto suffix = utf8(file.filename()).substr(utf8(libraryStem(file)).size());
    if (name.size() + suffix.size() > 255) return {};
    const auto filename = name + suffix;
    return file.parent_path() / std::u8string(filename.begin(), filename.end());
}

bool PatchCatalog::canRename(const CatalogPatch& patch) const
{
    return !patch.file.empty() && patch.error.empty() && patch.archiveEntry.empty() &&
           libraryFileKind(patch.file) == LibraryFileKind::patch && !linked(patch.file);
}

bool PatchCatalog::renamePatch(const CatalogPatch& original, const std::string& name,
                               std::string& id, std::string& error)
{
    try {
        const auto destination = original.renamedFile(name);
        if (destination.empty())
            throw std::runtime_error("Enter a valid sound name without a folder or reserved filename characters.");
        return replaceLocalPatch(original, destination, nullptr, id, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}

bool PatchCatalog::saveLocalPatch(const CatalogPatch& original, const std::string& xml,
                                  std::string& id, std::string& error)
{
    try {
        auto destination = original.file;
        if (!isXmlPatchFile(destination)) {
            if (libraryExtension(destination) != ".sy1" || !isContinuousPatch(original.patch.text))
                throw std::runtime_error("Only local Synth1X presets can be saved in place. Use Save as.");
            parseContinuousPatch(original.patch.text);
            destination.replace_extension(presetExtension);
        }
        if (xml.size() > PatchLibrary::maximumPatchBytes)
            throw std::runtime_error("The preset exceeds the file size limit.");
        parseXmlPatch(xml);
        return replaceLocalPatch(original, destination, &xml, id, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}

namespace
{
void moveLibraryMetadata(std::vector<PatchFileChange>& changes, const fs::path& root,
                         const std::string& oldId, const std::string& newId)
{
    if (oldId == newId) return;
    for (const auto sidecar : {favorites, tagPath}) {
        const auto from = sidecar(root, oldId), to = sidecar(root, newId);
        requireLocalPath(root, from);
        requireLocalPath(root, to);
        if (fs::exists(fs::symlink_status(to)))
            throw std::runtime_error("The new filename already has library metadata. Choose another name.");
        if (fs::exists(fs::symlink_status(from))) {
            auto bytes = read(from, 16384);
            changes.push_back({to, std::nullopt, bytes});
            changes.push_back({from, std::move(bytes), std::nullopt});
        }
    }
    requireLocalPath(root, root / "programs");
    for (int number = 0; number < PatchCatalog::programCount; ++number) {
        const auto path = programPath(root, number);
        const auto assignment = programId(path);
        if (assignment == newId)
            throw std::runtime_error("The new filename has a Program Change assignment. Choose another name.");
        if (assignment == oldId)
            changes.push_back({path, oldId, newId});
    }
}
}

// Rename edits only the on-disk title. Save includes edits from the active A/B slot.
bool PatchCatalog::replaceLocalPatch(const CatalogPatch& original, const fs::path& destination,
                                     const std::string* savedXml, std::string& id, std::string& error)
{
    try {
        requireRoot(directory);
        const auto root = PresetFiles(directory, settings).directory();
        const auto& source = original.file;
        if (!canRename(original) || original.id != PresetFiles::identity(libraryPathUtf8(source.lexically_relative(root))))
            throw std::runtime_error("Only local preset files can be changed. Use Save as.");
        requireLocalPath(root, source);
        requireLocalPath(root, destination);
        const auto newId = PresetFiles::identity(libraryPathUtf8(destination.lexically_relative(root)));
        auto before = read(source, PatchLibrary::maximumPatchBytes);
        if (!original.matchesFile(before))
            throw std::runtime_error("The original preset changed. Refresh or use Save as.");
        auto after = savedXml ? *savedXml : renamePatchTitle(before, utf8(libraryStem(destination)));
        if (after.size() > PatchLibrary::maximumPatchBytes)
            throw std::runtime_error("The preset exceeds the file size limit.");

        // Count this as a replacement even at the library limit. Hold the
        // same locks used by imports, favorites, assignments and tag editors.
        requireLocalPath(root, root / ".library.lock");
        LibraryWriteBatch batch;
        batch.check(root, source, after);
        requireLocalPath(root, root / "tags/settings.lock");
        const SettingsWriteLock tagLock(root / "tags");
        if (PresetFiles::isManagedPatch(root, source) || read(source, PatchLibrary::maximumPatchBytes) != before)
            throw std::runtime_error("The original preset changed. Refresh or use Save as.");
        const bool exists = fs::exists(fs::symlink_status(destination));
        // A case-only rename on a case-insensitive volume can refer to the
        // original directory entry. Never retire a separate hard link.
        if (exists && source != destination &&
            (savedXml || !fs::equivalent(source, destination) || fs::hard_link_count(source) != 1))
            throw std::runtime_error("The preset file already exists. Choose another name.");
        for (const auto& record : LibraryUrlCache(root, settings).sources()) {
            const auto linked = root / record.filename;
            std::error_code ignored;
            if (source == linked || destination == linked || fs::equivalent(source, linked, ignored))
                throw std::runtime_error("This file is linked to a URL. Use Save as or unlink it first.");
        }

        std::vector<PatchFileChange> changes;
        // Only a case change on a case-insensitive volume needs the old name freed first.
        if (source == destination)
            changes.push_back({source, before, after});
        else {
            if (exists) changes.push_back({source, before, std::nullopt});
            changes.push_back({destination, std::nullopt, after});
        }
        moveLibraryMetadata(changes, root, original.id, newId);
        if (!exists) changes.push_back({source, before, std::nullopt});
        const auto staging = createLibraryStagingDirectory(source);
        std::error_code ignored;
        try {
            for (std::size_t i = 0; i < changes.size(); ++i)
                changes[i].apply(staging, i);
            PatchCatalog next(directory, settings);
            if (!next.reload(error)) throw std::runtime_error(error);
            const auto* saved = next.findPatch(newId);
            if (!saved || !saved->error.empty() || !saved->matchesFile(after))
                throw std::runtime_error("Cannot open the saved preset.");
            id = newId;
            *this = std::move(next);
        } catch (...) {
            bool restored = true;
            for (auto it = changes.rbegin(); it != changes.rend(); ++it)
                if (!it->restore()) restored = false;
            if (!restored)
                throw std::runtime_error("Could not restore all library files. Check " + libraryPathUtf8(staging));
            fs::remove_all(staging, ignored);
            throw;
        }
        fs::remove_all(staging, ignored);
        return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}

std::string PatchCatalog::readProgramAssignment(int number, std::string& error) const
{
    try {
        auto id = programId(programPath(directory, number));
        error.clear();
        return id;
    } catch (const std::exception& e) { error = e.what(); return {}; }
}

bool PatchCatalog::readProgramAssignments(std::array<std::string, programCount>& assignments,
                                          std::string& error) const
{
    try {
        std::array<std::string, programCount> next;
        for (int number = 0; number < programCount; ++number)
            next[number] = programId(programPath(directory, number));
        assignments = std::move(next);
        error.clear();
        return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}

bool PatchCatalog::assignProgram(int number, const std::string& id, std::string& error)
{
    try {
        const auto path = programPath(directory, number);
        const SettingsWriteLock lock(directory, ".library.lock");
        const auto* patch = findPatch(id);
        if (!patch || !patch->error.empty() || !fs::is_regular_file(favorites(directory, id)))
            throw std::runtime_error("Choose a playable sound marked as a favorite.");
        requireCurrentSource(*patch);
        if (id.size() > 32768)
            throw std::runtime_error("The sound identifier is too long to assign.");
        if (fs::exists(path))
            throw std::runtime_error("This Program Change number is already assigned.");
        return PresetFiles::createLibraryFile(path, id, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}

bool PatchCatalog::clearProgram(int number, const std::string& expectedId, std::string& error)
{
    try {
        const auto path = programPath(directory, number);
        const SettingsWriteLock lock(directory, ".library.lock");
        // Orphaned assignments can still be cleared after a refresh.
        if (const auto* patch = findPatch(expectedId)) requireCurrentSource(*patch);
        if (expectedId.empty() || programId(path) != expectedId || !fs::remove(path))
            throw std::runtime_error("This Program Change assignment has changed.");
        error.clear();
        return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}

const CatalogPatch* PatchCatalog::findPatch(const std::string& id) const noexcept
{
    const auto found = std::find_if(entries.begin(), entries.end(),
        [&](const auto& patch) { return patch.id == id; });
    return found == entries.end() ? nullptr : &*found;
}

bool PatchCatalog::setFavorite(const std::string& id,bool favorite,std::string& error) {
    try {
        requireRoot(directory);
        const SettingsWriteLock lock(directory, ".library.lock");
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& p){return p.id==id;});
        if(found==entries.end())throw std::runtime_error("This patch is no longer in the library. Refresh the list.");
        requireCurrentSource(*found);
        fs::create_directories(favorites(directory,id).parent_path());
        if(favorite)replaceText(favorites(directory,id),"favorite\n");else fs::remove(favorites(directory,id));
        found->favorite=favorite;error.clear();return true;
    } catch(const std::exception& e){error=e.what();return false;}
}
bool PatchCatalog::setTags(const std::string& id,const std::string& text,std::string& error) {
    try {
        requireRoot(directory);
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& p){return p.id==id;});
        if(found==entries.end())throw std::runtime_error("This patch is no longer in the library. Refresh the list.");
        auto manual = splitTags(text);
        updateOverrides(directory, *found, [&](TagOverrides& tags) { tags.manual = std::move(manual); });
        error.clear();return true;
    } catch(const std::exception& e){error=e.what();return false;}
}
bool PatchCatalog::hideAutomaticTag(const std::string& id,const std::string& tag,std::string& error) {
    try {
        requireRoot(directory);
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& p){return p.id==id;});
        if(found==entries.end())throw std::runtime_error("This patch is no longer in the library.");
        if(std::none_of(found->automaticTags.begin(),found->automaticTags.end(),[&](const auto& suggestion){return suggestion.tag==tag;}))
            throw std::runtime_error("This automatic tag is no longer available.");
        updateOverrides(directory, *found, [&](TagOverrides& tags) {
            if (std::none_of(tags.hidden.begin(), tags.hidden.end(), [&](const auto& other) { return lower(tag) == lower(other); }))
                tags.hidden.push_back(tag);
        });
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
bool PatchCatalog::restoreAutomaticTags(const std::string& id,std::string& error) {
    try {
        requireRoot(directory);
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& p){return p.id==id;});
        if(found==entries.end())throw std::runtime_error("This patch is no longer in the library.");
        updateOverrides(directory, *found, [](TagOverrides& tags) { tags.hidden.clear(); });
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
std::vector<CatalogBank> PatchCatalog::banks() const {
    std::map<std::string,std::string> unique;
    for(const auto& patch:entries) {
        unique.emplace(patch.bankId,patch.bankName);
        if(patch.file.empty())continue;
        for(auto slash=patch.bankId.find('/');slash!=std::string::npos;slash=patch.bankId.find('/',slash+1)) {
            const auto parent=patch.bankId.substr(0,slash);
            if(!parent.empty())unique.emplace(parent,parent);
        }
    }
    std::vector<CatalogBank> result;
    for(const auto& [id,name]:unique)result.push_back({id,name});
    std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    return result;
}
std::vector<std::size_t> PatchCatalog::search(const CatalogFilter& filter)const {
    const auto bank=filterPath(filter.bankId);
    std::istringstream input(lower(filter.query));std::vector<std::string> terms;
    for(std::string term;input>>term;)terms.push_back(std::move(term));
    std::vector<std::size_t> result;
    for(std::size_t i=0;i<entries.size();++i) {
        const auto& p=entries[i];
        if(filter.registeredOnly && std::find(filter.registeredIds.begin(),filter.registeredIds.end(),p.id)==filter.registeredIds.end())continue;
        if((!bank.empty() && p.bankId!=bank) || (filter.favoritesOnly && !p.favorite))continue;
        const auto tags=p.allTags();
        const auto contains=[&](const auto& selected) {
            return std::any_of(tags.begin(),tags.end(),[&](const auto& tag){return lower(tag)==lower(selected);});
        };
        if((!filter.tag.empty() && !contains(filter.tag)) ||
            !std::all_of(filter.selectedTags.begin(),filter.selectedTags.end(),contains))continue;
        const auto haystack=lower(p.patch.name+" "+p.bankName+" "+p.location+" "+p.archiveEntry+" "+tagText(tags));
        if(std::all_of(terms.begin(),terms.end(),[&](const auto& term){return haystack.find(term)!=std::string::npos;}))result.push_back(i);
    }
    return result;
}
}
