#include "LibraryFiles.h"
#include "PresetFiles.h"
#include "editor/EditorResize.h"
#include <tinyxml2.h>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace synth1x::host
{
namespace fs = std::filesystem;
namespace
{
fs::path environmentPath(const char *name)
{
#ifdef _WIN32
    std::wstring key;
    while (*name)
        key += static_cast<wchar_t>(*name++);
    auto n = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (!n)
        return {};
    std::wstring value(n, L'\0');
    GetEnvironmentVariableW(key.c_str(), value.data(), n);
    value.resize(n - 1);
    return fs::path(value);
#else
    auto value = std::getenv(name);
    return value ? fs::path(value) : fs::path{};
#endif
}

constexpr char settingsFile[] = "settings.xml";
constexpr std::uintmax_t settingsLimit = 64 * 1024;
constexpr char scaleKey[] = "editorScale";
constexpr char libraryKey[] = "presetDirectory";

// Serialize read/modify/write across instances, including different host processes.
// The OS releases the lock if the process exits. Reuse the same lock file inode.
class SettingsWriteLock
{
public:
    explicit SettingsWriteLock(const fs::path& directory)
    {
        fs::create_directories(directory);
        const auto path = directory / "settings.lock";
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE)
        {
            OVERLAPPED range{};
            if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &range))
                return;
            CloseHandle(handle);
        }
#else
        handle = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (handle >= 0)
        {
            if (flock(handle, LOCK_EX) == 0)
                return;
            close(handle);
        }
#endif
        throw std::runtime_error("Cannot lock the Synth1X settings file.");
    }

    ~SettingsWriteLock()
    {
#ifdef _WIN32
        OVERLAPPED range{};
        UnlockFileEx(handle, 0, 1, 0, &range);
        CloseHandle(handle);
#else
        close(handle);
#endif
    }

    SettingsWriteLock(const SettingsWriteLock&) = delete;
    SettingsWriteLock& operator=(const SettingsWriteLock&) = delete;

private:
#ifdef _WIN32
    HANDLE handle;
#else
    int handle;
#endif
};

tinyxml2::XMLElement* readUserSettings(const fs::path& directory, tinyxml2::XMLDocument& doc)
{
    const auto path = directory / settingsFile;
    if (!fs::exists(path))
        return nullptr;
    const auto bytes = readLibraryFile(path, settingsLimit);
    if (doc.Parse(bytes.data(), bytes.size()) != tinyxml2::XML_SUCCESS)
        throw std::runtime_error("Cannot read settings.xml. The existing file was preserved.");
    auto* settings = doc.RootElement();
    const char* version = settings ? settings->Attribute("version") : nullptr;
    if (!settings || std::string_view(settings->Name()) != "Settings"
        || !version || std::string_view(version) != "1" || settings->NextSiblingElement())
        throw std::runtime_error("Unsupported settings.xml format. The existing file was preserved.");
    return settings;
}

bool validEditorScale(float scale)
{
    return std::isfinite(scale) && scale >= editor::editorMinimumScale && scale <= editor::editorMaximumScale;
}

std::optional<float> parseEditorScale(const std::string& value)
{
    std::istringstream input(value);
    input.imbue(std::locale::classic());
    float scale;
    if (input >> scale && (input >> std::ws).eof() && validEditorScale(scale))
        return scale;
    return {};
}

std::string formatEditorScale(float scale)
{
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10) << scale;
    return output.str();
}

fs::path parseLibraryDirectory(const std::string& value)
{
    try
    {
        if (value.find('\0') != std::string::npos)
            return {};
        const fs::path path(std::u8string(value.begin(), value.end()));
        return path.is_absolute() ? path : fs::path{};
    }
    catch (const std::exception&)
    {
        return {};
    }
}

std::string readLegacyLibrarySetting(const fs::path& directory)
{
    try
    {
        return readLibraryFile(directory / "preset-directory", settingsLimit);
    }
    catch (const std::exception&)
    {
        return {};
    }
}

std::string readUserSetting(const fs::path& directory, const char* key)
{
    try
    {
        tinyxml2::XMLDocument doc;
        if (const auto* settings = readUserSettings(directory, doc))
            if (const auto* value = settings->Attribute(key))
                return value;
    }
    catch (const std::exception&)
    {
    }
    return {};
}

bool updateUserSetting(const fs::path& directory, const char* key, const std::string& value, std::string& error)
{
    try
    {
        const SettingsWriteLock lock(directory);
        tinyxml2::XMLDocument doc;
        auto* settings = readUserSettings(directory, doc);
        if (!settings)
        {
            settings = doc.NewElement("Settings");
            settings->SetAttribute("version", 1);
            doc.InsertEndChild(settings);
        }
        settings->SetAttribute(key, value.c_str());
        // Import the legacy library location when saving zoom before a library location has been set.
        if (!settings->Attribute(libraryKey))
        {
            const auto path = readLegacyLibrarySetting(directory);
            if (!parseLibraryDirectory(path).empty())
                settings->SetAttribute(libraryKey, path.c_str());
        }
        tinyxml2::XMLPrinter printer;
        doc.Print(&printer);
        std::string xml = printer.CStr();
        // XML normalizes literal CRs on read. POSIX paths can contain CR.
        for (std::size_t pos = 0; (pos = xml.find('\r', pos)) != std::string::npos; pos += 5)
            xml.replace(pos, 1, "&#13;");
        if (xml.size() > settingsLimit)
            throw std::runtime_error("The Synth1X settings file is too large.");
        return writeLibraryFile(directory / settingsFile, xml, true, error);
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return false;
    }
}
} // namespace

fs::path PresetFiles::settingsDirectory()
{
#ifdef _WIN32
    auto home = environmentPath("APPDATA");
#elif defined(__APPLE__)
    auto home = environmentPath("HOME");
    if (!home.empty())
        home /= "Library/Application Support";
#else
    auto home = environmentPath("XDG_DATA_HOME");
    if (home.empty())
    {
        home = environmentPath("HOME");
        if (!home.empty())
            home /= ".local/share";
    }
#endif
    if (home.empty())
        throw std::runtime_error("The user data directory is unavailable.");
    return home / "Synth1X";
}
fs::path PresetFiles::defaultDirectory() { return settingsDirectory() / "Library"; }

fs::path PresetFiles::configuredDirectory(const fs::path& directory)
{
    const auto configured = parseLibraryDirectory(readUserSetting(directory, libraryKey));
    if (!configured.empty())
        return configured;
    const auto legacy = parseLibraryDirectory(readLegacyLibrarySetting(directory));
    return legacy.empty() ? directory / "Library" : legacy;
}

bool PresetFiles::configureDirectory(const fs::path& path, std::string& error, const fs::path& directory)
{
    try
    {
        fs::create_directories(path);
        return updateUserSetting(directory.empty() ? settingsDirectory() : directory, libraryKey,
                                 libraryPathUtf8(fs::weakly_canonical(fs::absolute(path))), error);
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return false;
    }
}

float PresetFiles::loadDefaultEditorScale(const fs::path& directory)
{
    return parseEditorScale(readUserSetting(directory, scaleKey)).value_or(1.f);
}

bool PresetFiles::saveDefaultEditorScale(const fs::path& directory, float scale, std::string& error)
{
    if (!validEditorScale(scale))
    {
        error = "The editor scale must be between 50% and 400%.";
        return false;
    }
    return updateUserSetting(directory, scaleKey, formatEditorScale(scale), error);
}
} // namespace synth1x::host
