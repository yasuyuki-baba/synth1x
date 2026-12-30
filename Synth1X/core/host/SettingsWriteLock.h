#pragma once
#include <filesystem>
#include <stdexcept>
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
// Serialize read/modify/write across instances, including different host processes.
// The OS releases the lock if the process exits. Reuse the same lock file inode.
class SettingsWriteLock
{
public:
    explicit SettingsWriteLock(const std::filesystem::path& directory, const char* filename = "settings.lock")
    {
        std::filesystem::create_directories(directory);
        const auto path = directory / filename;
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
}
