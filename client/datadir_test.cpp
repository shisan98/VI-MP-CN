// Where the client keeps its files (datadir.h), with copies of this program under the client's names. No game.
#include "datadir.h"

#include <cstdio>
#include <filesystem>

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

void touch(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

// This program's file, loaded again under another name: a module of that name, without running anything of it.
HMODULE as(const std::wstring& path) {
    CopyFileW(datadir::modulePath(nullptr).c_str(), path.c_str(), FALSE);
    return LoadLibraryExW(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
}
}  // namespace

int main() {
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring root = std::wstring(tmp) + L"vimp-datadir-" + std::to_wstring(GetCurrentProcessId()) + L"\\";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const std::wstring mods = root + L"mods\\", roaming = root + L"\x0424\x0435\x0434\x043e\x0441";  // a user's name in Cyrillic
    check(datadir::make(mods) && datadir::make(roaming + L"\\"), "folders are made, with those above them");
    SetEnvironmentVariableW(L"APPDATA", roaming.c_str());
    SetEnvironmentVariableW(L"VIMP_DATA_DIR", nullptr);

    HMODULE dll = as(mods + L"vimp.dll");
    check(dll != nullptr, "a module named vimp.dll");
    const std::wstring dir = datadir::of(dll);
    const bool named = !datadir::ansi(roaming + L"\\").empty();  // false: this code page has no Cyrillic and the disk no short names
    check(dir == (named ? roaming + L"\\ViMP\\client\\" : mods), "vimp.dll keeps its files in the data folder");
    if (named) {
        const std::string a = datadir::ansi(dir);
        check(!a.empty() && a.find('?') == std::string::npos && GetFileAttributesA(a.c_str()) != INVALID_FILE_ATTRIBUTES,
              "the calls of the code page reach it");
    }
    check(!datadir::olderClientBeside(dll), "vimp.dll alone plays");

    HMODULE asi = as(mods + L"vimp.asi");
    check(datadir::of(asi) == mods, "vimp.asi keeps its files beside itself");
    check(datadir::olderClientBeside(dll), "vimp.dll leaves the game to a vimp.asi beside it");
    check(!datadir::olderClientBeside(asi), "and vimp.asi plays");

    SetEnvironmentVariableW(L"VIMP_DATA_DIR", (root + L"own").c_str());
    check(datadir::of(dll) == root + L"own\\" && datadir::of(asi) == root + L"own\\", "VIMP_DATA_DIR names it for both");
    touch(root + L"file");
    SetEnvironmentVariableW(L"VIMP_DATA_DIR", (root + L"file").c_str());
    check(datadir::of(dll) == mods, "a folder that cannot be made: beside the module");

    if (dll) FreeLibrary(dll);
    if (asi) FreeLibrary(asi);
    std::filesystem::remove_all(root, ec);
    printf(g_failed ? "%d failed\n" : "all good\n", g_failed);
    return g_failed ? 1 : 0;
}
