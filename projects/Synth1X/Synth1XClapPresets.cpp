#include "Synth1X.h"
#include "Synth1XClapPresets.h"

#include "host/PresetFiles.h"
#include <clap/factory/preset-discovery.h>
#include <fstream>
#include <string_view>

namespace
{
namespace fs = std::filesystem;
constexpr char extension[] = ".s1xpreset";
constexpr uintmax_t maximumPresetBytes = 16 * 1024 * 1024;
constexpr clap_preset_discovery_provider_descriptor_t descriptor{
    CLAP_VERSION, "io.github.yasuyuki-baba.Synth1X.favorites", "Synth1X Favorites", PLUG_MFR};
constexpr clap_universal_plugin_id_t pluginId{"clap", BUNDLE_DOMAIN "." BUNDLE_MFR "." BUNDLE_NAME};

fs::path pathFromUtf8(const char* text)
{
    const std::string_view utf8Text(text);
    return fs::path(std::u8string(utf8Text.begin(), utf8Text.end()));
}

std::string utf8(const fs::path& path)
{
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

bool isPreset(uint32_t kind, const char* location)
{
    return kind == CLAP_PRESET_DISCOVERY_LOCATION_FILE && location
        && pathFromUtf8(location).extension() == extension;
}

struct Provider
{
    const clap_preset_discovery_indexer_t* indexer;
    std::string directory;
    clap_preset_discovery_provider_t api{
        &descriptor, this,
        [](auto* provider) {
            auto& self = *static_cast<Provider*>(provider->provider_data);
            const clap_preset_discovery_filetype_t type{
                "Synth1X Preset", "Synth1X saved sound", extension + 1};
            const clap_preset_discovery_location_t location{
                CLAP_PRESET_DISCOVERY_IS_USER_CONTENT | CLAP_PRESET_DISCOVERY_IS_FAVORITE,
                "Synth1X Favorites", CLAP_PRESET_DISCOVERY_LOCATION_FILE, self.directory.c_str()};
            if (!self.indexer->declare_filetype(self.indexer, &type))
                return false;
            std::error_code error;
            // A clean profile has no published Favorites directory to crawl.
            if (!fs::is_directory(pathFromUtf8(self.directory.c_str()), error))
                return true;
            return self.indexer->declare_location(self.indexer, &location);
        },
        [](auto* provider) { delete static_cast<Provider*>(provider->provider_data); },
        [](auto*, uint32_t kind, const char* location, const auto* receiver) {
            try {
                if (!isPreset(kind, location))
                    return false;
                const auto path = pathFromUtf8(location);
                const auto size = fs::file_size(path);
                if (size == 0 || size > maximumPresetBytes)
                    return false;
                const auto name = utf8(path.stem());
                if (!receiver->begin_preset(receiver, name.c_str(), nullptr))
                    return false;
                receiver->add_plugin_id(receiver, &pluginId);
                return true;
            } catch (const std::exception&) {
                return false;
            }
        },
        [](auto*, const char*) -> const void* { return nullptr; }
    };
};

constexpr clap_preset_discovery_factory_t factory{
    [](auto*) -> uint32_t { return 1; },
    [](auto*, uint32_t index) { return index == 0 ? &descriptor : nullptr; },
    [](auto*, const auto* indexer, const char* id) -> const clap_preset_discovery_provider_t* {
        if (std::string_view(id) != descriptor.id)
            return nullptr;
        try {
            const auto directory = synth1x::host::PresetFiles::settingsDirectory() / "DAW Favorites" / "CLAP";
            return &(new Provider{indexer, utf8(directory)})->api;
        } catch (const std::exception&) {
            return nullptr;
        }
    }
};
}

const void* synth1xClapPresetFactory(const char* id)
{
    const std::string_view request(id);
    return request == CLAP_PRESET_DISCOVERY_FACTORY_ID || request == CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT
        ? &factory : nullptr;
}

bool Synth1X::presetLoadFromLocation(uint32_t kind, const char* location, const char* key) noexcept
{
    try {
        if (key || !isPreset(kind, location))
            return false;
        const auto path = pathFromUtf8(location);
        const auto size = fs::file_size(path);
        if (size == 0 || size > maximumPresetBytes)
            return false;
        std::ifstream file(path, std::ios::binary);
        std::vector<char> bytes(static_cast<size_t>(size));
        if (!file.read(bytes.data(), static_cast<std::streamsize>(size)))
            return false;
        iplug::IByteChunk state;
        state.PutBytes(bytes.data(), static_cast<int>(bytes.size()));
        if (UnserializeState(state, 0) < 0)
            return false;
        OnRestoreState();
        const auto* host = _host.host();
        if (const auto* params = static_cast<const clap_host_params_t*>(host->get_extension(host, CLAP_EXT_PARAMS)))
            params->rescan(host, CLAP_PARAM_RESCAN_VALUES);
        if (const auto* presetLoad = static_cast<const clap_host_preset_load_t*>(
                host->get_extension(host, CLAP_EXT_PRESET_LOAD)))
            presetLoad->loaded(host, kind, location, key);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
