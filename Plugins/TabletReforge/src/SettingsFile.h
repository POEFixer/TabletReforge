#pragma once
// config/settings.json on disk: read so that a file that cannot be read is told from a new install, written
// only when the text changed and in one step (a temporary file flushed to disk, then renamed over it). What
// a failed read holds back is CycleGuards.h SettingsFileGuard's. No SDK and no JSON here:
// tests/CycleGuardsTests.cpp runs it on real files.
#include "CycleGuards.h"

#include <Windows.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace TabletReforgeSettings {
using TabletReforgeGuards::SettingsLoad;

class FileHandle {
public:
    explicit FileHandle(HANDLE handle) : handle_(handle) {}
    ~FileHandle() { if (Open()) ::CloseHandle(handle_); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    bool Open() const { return handle_ != INVALID_HANDLE_VALUE; }
    HANDLE Get() const { return handle_; }

private:
    HANDLE handle_;
};

struct FileText {
    SettingsLoad result = SettingsLoad::Unreadable;   // Missing, Loaded (its text) or Unreadable
    std::string text;
};
inline FileText ReadText(const std::filesystem::path& path) {
    const FileHandle file(::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    FileText out;
    if (!file.Open()) {
        const DWORD error = ::GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) out.result = SettingsLoad::Missing;
        return out;
    }
    char buffer[16 * 1024];
    for (;;) {
        DWORD count = 0;
        if (!::ReadFile(file.Get(), buffer, sizeof(buffer), &count, nullptr)) return FileText{};
        if (count == 0) break;
        out.text.append(buffer, count);
    }
    out.result = SettingsLoad::Loaded;
    return out;
}

inline bool Exists(const std::filesystem::path& path) {
    return ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// keepOldAs: the name suffix the file in the way is kept under (nullptr: it is replaced).
inline bool WriteText(const std::filesystem::path& path, const std::string& text, const wchar_t* keepOldAs) {
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
    auto temporary = path;
    temporary += L".tmp";
    bool written = false;
    {
        const FileHandle file(::CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD count = 0;
        written = file.Open() &&
            ::WriteFile(file.Get(), text.data(), static_cast<DWORD>(text.size()), &count, nullptr) &&
            count == text.size() && ::FlushFileBuffers(file.Get());
    }
    if (written && keepOldAs && Exists(path)) {
        auto kept = path;
        kept += keepOldAs;
        written = ::MoveFileExW(path.c_str(), kept.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
    }
    if (written && ::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    ::DeleteFileW(temporary.c_str());
    return false;
}

// The plugin's settings file: what is on disk, what may be written over it and when.
class SettingsFile {
public:
    using Clock = TabletReforgeGuards::Clock;

    // Reads the file; apply(text) takes the settings over, or returns false (it changed nothing) when the
    // text holds none.
    template <class Apply>
    SettingsLoad Load(const std::filesystem::path& path, Clock::time_point now, Apply&& apply) {
        SettingsLoad result = SettingsLoad::Unreadable;   // also when there is no memory for it now
        try {
            FileText file = ReadText(path);
            result = file.result;
            if (result == SettingsLoad::Loaded) {
                if (apply(std::as_const(file.text))) onDisk_ = std::move(file.text);
                else result = SettingsLoad::Corrupt;
            }
        } catch (...) { result = SettingsLoad::Unreadable; }
        guard_.OnLoad(result, now);
        return result;
    }

    // Held: a failed read holds the write back (SettingsFileGuard). Unchanged: the file already holds this
    // text, nothing is written.
    enum class Saved { Held, Unchanged, Written, Failed };
    Saved Save(const std::filesystem::path& path, const std::string& text, Clock::time_point now) {
        if (guard_.Holding()) return Saved::Held;
        const bool unchanged = text == onDisk_ && Exists(path);
        bool written = unchanged;
        try {
            if (!unchanged && WriteText(path, text, OldFileSuffix())) { written = true; onDisk_ = text; }
        } catch (...) { written = false; }
        guard_.OnWrite(written, now);
        return unchanged ? Saved::Unchanged : (written ? Saved::Written : Saved::Failed);
    }

    void OnUserChange() { guard_.OnUserChange(); }
    const TabletReforgeGuards::SettingsFileGuard& Guard() const { return guard_; }

private:
    const wchar_t* OldFileSuffix() const {
        if (!guard_.ReplacesOldFile()) return nullptr;
        return guard_.LastLoad() == SettingsLoad::Corrupt ? L".corrupt" : L".unreadable";
    }
    TabletReforgeGuards::SettingsFileGuard guard_;
    std::string onDisk_;   // the text last read from the file or written to it
};
} // namespace TabletReforgeSettings
