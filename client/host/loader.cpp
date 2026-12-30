// The loader, for a game layer that loads no mods by itself (VIctory, a larp older than its own mods loader).
//
// Built as xinput1_4.dll and placed beside the layer's program. The program imports xinput1_4.dll and Windows
// looks in the program's folder first, so this copy is loaded instead of the system's. It does two things:
//   1. hands every XInput call, by name or by ordinal, to the system's xinput1_4.dll, unchanged;
//   2. loads the client from the mods folder: <package>\mods (the folder above the program's), else
//      <program folder>\mods. Without a client there it only passes XInput through. The client is vimp.dll, or the
//      vimp.asi of a VI:MP up to 0.4.0-beta.1; with both there, vimp.asi, as vimp.dll itself has it (datadir.h).
// It writes one line to vimp-loader.log in the client's data folder. Taking the file away undoes it.
// Adapted from ViceHook's loader (MIT, see LICENSE-ViceHook), which loaded ViceHook.dll. Launchers up to 0.3.x know
// their loader by that name being in the file: this comment is not in it, vimpLoaderIs is.
#include <windows.h>
#include <share.h>

#include <cstdio>
#include <string>

#include "../datadir.h"

namespace {

HMODULE g_self;

// The system's exports, by the ordinal or name they are asked for (the same as the system DLL's).
enum Fn { kEnable, kAudioIds, kBattery, kCaps, kKeystroke, kState, kSetState,
          kStateEx, kWaitGuide, kCancelGuide, kPowerOff, kBaseBus, kCapsEx, kCount };
const char* const kNames[kCount] = {"XInputEnable", "XInputGetAudioDeviceIds", "XInputGetBatteryInformation",
                                    "XInputGetCapabilities", "XInputGetKeystroke", "XInputGetState", "XInputSetState",
                                    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
const WORD kOrdinals[kCount] = {0, 0, 0, 0, 0, 0, 0, 100, 101, 102, 103, 104, 108};
FARPROC g_fn[kCount];
INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

BOOL CALLBACK resolve(PINIT_ONCE, void*, void**) {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 16) return TRUE;
    wcscat_s(path, L"\\xinput1_4.dll");
    // By its full path: the system's copy, not this one (which already holds the name xinput1_4.dll).
    HMODULE real = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!real || real == g_self) return TRUE;
    for (int i = 0; i < kCount; i++)
        g_fn[i] = GetProcAddress(real, kNames[i] ? kNames[i] : MAKEINTRESOURCEA(kOrdinals[i]));
    return TRUE;
}

template <class F>
F real(Fn i) {
    InitOnceExecuteOnce(&g_once, resolve, nullptr, nullptr);
    return reinterpret_cast<F>(g_fn[i]);
}

std::wstring folderOf(const std::wstring& path) {
    size_t cut = path.find_last_of(L"\\/");
    return cut == std::wstring::npos ? std::wstring() : path.substr(0, cut);
}

bool isFile(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// What this loader is told by (is_our_loader in cli/src/main.rs), and what a launcher before it looks for: with it a
// player who goes back to an older VI:MP gets that one's loader put over this one instead of a refusal.
extern "C" __declspec(dllexport) const wchar_t vimpLoaderIs[] = L"VimpLoader, formerly ViceHook.dll's";

DWORD WINAPI loadClient(void*) {
    if (GetModuleHandleW(L"vimp.dll") || GetModuleHandleW(L"vimp.asi")) return 0;  // already loaded some other way
    wchar_t self[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_self, self, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 0;
    std::wstring here = folderOf(self), dll;
    for (const std::wstring& dir : {folderOf(here) + L"\\mods", here + L"\\mods"})
        for (const wchar_t* name : {L"\\vimp.asi", L"\\vimp.dll"})
            if (dll.empty() && isFile(dir + name)) dll = dir + name;
    if (dll.empty()) return 0;  // no client: XInput only

    HMODULE client = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    DWORD err = client ? 0 : GetLastError();
    const std::wstring logDir = client ? datadir::of(client) : folderOf(dll) + L"\\";
    if (FILE* f = _wfsopen((logDir + L"vimp-loader.log").c_str(), L"w", _SH_DENYNO)) {
        if (client) fwprintf(f, L"loaded %ls into %ls\n", dll.c_str(), self);
        else fwprintf(f, L"could not load %ls (error %lu)\n", dll.c_str(), err);
        fclose(f);
    }
    return 0;
}

}  // namespace

// The exports (the .def file gives them the system DLL's names and ordinals). Without the system DLL each
// answers as XInput does with no controller.
extern "C" {
void WINAPI vhXInputEnable(BOOL enable) {
    if (auto f = real<void(WINAPI*)(BOOL)>(kEnable)) f(enable);
}
DWORD WINAPI vhXInputGetAudioDeviceIds(DWORD user, LPWSTR render, UINT* renderCount, LPWSTR capture, UINT* captureCount) {
    auto f = real<DWORD(WINAPI*)(DWORD, LPWSTR, UINT*, LPWSTR, UINT*)>(kAudioIds);
    return f ? f(user, render, renderCount, capture, captureCount) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetBatteryInformation(DWORD user, BYTE type, void* info) {
    auto f = real<DWORD(WINAPI*)(DWORD, BYTE, void*)>(kBattery);
    return f ? f(user, type, info) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetCapabilities(DWORD user, DWORD flags, void* caps) {
    auto f = real<DWORD(WINAPI*)(DWORD, DWORD, void*)>(kCaps);
    return f ? f(user, flags, caps) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetKeystroke(DWORD user, DWORD reserved, void* keystroke) {
    auto f = real<DWORD(WINAPI*)(DWORD, DWORD, void*)>(kKeystroke);
    return f ? f(user, reserved, keystroke) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetState(DWORD user, void* state) {
    auto f = real<DWORD(WINAPI*)(DWORD, void*)>(kState);
    return f ? f(user, state) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputSetState(DWORD user, void* vibration) {
    auto f = real<DWORD(WINAPI*)(DWORD, void*)>(kSetState);
    return f ? f(user, vibration) : ERROR_DEVICE_NOT_CONNECTED;
}
// The unnamed ones (ordinals 100-104, 108), which SDL and others ask for by number.
DWORD WINAPI vhXInputGetStateEx(DWORD user, void* state) {
    auto f = real<DWORD(WINAPI*)(DWORD, void*)>(kStateEx);
    return f ? f(user, state) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputWaitForGuideButton(DWORD user, DWORD flags, void* listen) {
    auto f = real<DWORD(WINAPI*)(DWORD, DWORD, void*)>(kWaitGuide);
    return f ? f(user, flags, listen) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputCancelGuideButtonWait(DWORD user) {
    auto f = real<DWORD(WINAPI*)(DWORD)>(kCancelGuide);
    return f ? f(user) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputPowerOffController(DWORD user) {
    auto f = real<DWORD(WINAPI*)(DWORD)>(kPowerOff);
    return f ? f(user) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetBaseBusInformation(DWORD user, void* info) {
    auto f = real<DWORD(WINAPI*)(DWORD, void*)>(kBaseBus);
    return f ? f(user, info) : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI vhXInputGetCapabilitiesEx(DWORD one, DWORD user, DWORD flags, void* caps) {
    auto f = real<DWORD(WINAPI*)(DWORD, DWORD, DWORD, void*)>(kCapsEx);
    return f ? f(one, user, flags, caps) : ERROR_DEVICE_NOT_CONNECTED;
}
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void*) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    g_self = inst;
    DisableThreadLibraryCalls(inst);
    // Not from DllMain itself (the loader lock is held): the thread runs once this DLL is loaded.
    if (HANDLE t = CreateThread(nullptr, 0, loadClient, nullptr, 0, nullptr)) CloseHandle(t);
    return TRUE;
}
