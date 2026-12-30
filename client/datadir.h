// Where the client keeps what it writes: vimp.ini, its logs, the resources' storage (KVP) and what the player answered.
//
// The game's mods folder holds vimp.dll and nothing else of ours: the rest is in %APPDATA%\ViMP\client, the same for
// every game layer, which the launcher (client_data in cli/src/clientdata.rs) works out the same way. VIMP_DATA_DIR
// names another folder for both (tests; two games that must not share their files).
//
// A client under the name vimp.asi keeps everything beside itself, as VI:MP did up to 0.4.0-beta.1: that is how VI:MP's macOS app and
// anything else that has not moved to vimp.dll installs it, and they read its log and write its vimp.ini there.
#pragma once
#include <windows.h>

#include <string>

namespace datadir {

inline std::wstring modulePath(HMODULE m) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(m, path.data(), static_cast<DWORD>(path.size()));
        if (n == 0) return {};
        if (n < path.size()) return path.resize(n), path;
        if (path.size() >= 32768) return {};
        path.resize(path.size() * 2);
    }
}

// The folder of a path, with its trailing backslash.
inline std::wstring folderOf(const std::wstring& path) { return path.substr(0, path.find_last_of(L"\\/") + 1); }

inline std::wstring nameOf(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/") + 1); }

inline bool isFile(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

inline std::wstring env(const wchar_t* name) {
    std::wstring v(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
    if (v.empty()) return {};
    v.resize(GetEnvironmentVariableW(name, v.data(), static_cast<DWORD>(v.size())));
    return v;
}

// Makes the folder and those above it. True when it is there.
inline bool make(const std::wstring& dir) {
    for (size_t at = dir.find_first_of(L"\\/", 3); at != std::wstring::npos; at = dir.find_first_of(L"\\/", at + 1))
        CreateDirectoryW(dir.substr(0, at).c_str(), nullptr);
    const DWORD a = GetFileAttributesW(dir.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// `dir` for the calls that take the Windows code page. A name it cannot write (a user called in Cyrillic on a Windows
// of another language) goes by its short name (C:\Users\5D2F~1); empty when it has none either.
inline std::string ansi(const std::wstring& dir) {
    const auto exact = [](const std::wstring& w) {
        BOOL lost = FALSE;
        // The UTF-8 code page takes every name and refuses the last argument.
        const bool utf8 = GetACP() == CP_UTF8;
        const DWORD flags = utf8 ? 0 : WC_NO_BEST_FIT_CHARS;
        const int n = WideCharToMultiByte(CP_ACP, flags, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, utf8 ? nullptr : &lost);
        if (n <= 0 || lost) return std::string();
        std::string s(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_ACP, flags, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    };
    std::string s = exact(dir);
    if (!s.empty()) return s;
    std::wstring brief(GetShortPathNameW(dir.c_str(), nullptr, 0), L'\0');
    if (brief.empty()) return {};
    brief.resize(GetShortPathNameW(dir.c_str(), brief.data(), static_cast<DWORD>(brief.size())));
    return exact(brief);
}

// The folder, with its trailing backslash, for the client (or a test) in module `self`.
inline std::wstring of(HMODULE self) {
    const std::wstring path = modulePath(self), beside = folderOf(path);
    std::wstring dir = env(L"VIMP_DATA_DIR");
    if (dir.empty()) {
        const std::wstring roaming = env(L"APPDATA");
        if (_wcsicmp(nameOf(path).c_str(), L"vimp.dll") != 0 || roaming.empty()) return beside;
        dir = roaming + L"\\ViMP\\client";
    }
    if (dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
    return make(dir) && !ansi(dir).empty() ? dir : beside;
}

// Whether this module leaves the game to a vimp.asi beside it. Our launcher takes that file out when it puts vimp.dll
// in, so one that is there came later: an older VI:MP was picked again, and two clients in one game would both play.
inline bool olderClientBeside(HMODULE self) {
    const std::wstring path = modulePath(self);
    return _wcsicmp(nameOf(path).c_str(), L"vimp.dll") == 0 && isFile(folderOf(path) + L"vimp.asi");
}

}  // namespace datadir
