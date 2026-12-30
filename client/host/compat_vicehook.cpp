// A small ViceHook.dll of VI:MP's own, for the programs that still ask a release for a file of that name: VI:MP's
// macOS app up to 0.3.x refuses a release without it, and a launcher up to 0.3.x copies it beside vimp.asi (the same
// file as vimp.dll, under the name those know). It is not
// ViceHook: all it does is load the vimp.asi beside it, since larp and its forks leave the .asi files beside a
// ViceHook.dll to it. A launcher from this version on never installs it. To be dropped once those are gone.
#include <windows.h>

#include <string>

namespace {

HMODULE g_self;

DWORD WINAPI loadClient(void*) {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 0;
    std::wstring asi = path;
    asi.resize(asi.find_last_of(L"\\/") + 1);
    asi += L"vimp.asi";
    LoadLibraryExW(asi.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);  // vimp-host.log is its log
    return 0;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void*) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    g_self = inst;
    DisableThreadLibraryCalls(inst);
    // Not from DllMain itself (the loader lock is held): the thread runs once this DLL is loaded.
    if (HANDLE t = CreateThread(nullptr, 0, loadClient, nullptr, 0, nullptr)) CloseHandle(t);
    return TRUE;
}
