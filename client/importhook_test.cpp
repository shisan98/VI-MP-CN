// importhook_test: which import entries our filters take (importhook.h), on this program's own import of
// GetAsyncKeyState: user32's, one held by an older vimp.asi that never unloaded, and not one another program holds.
#include "importhook.h"

#include <cstdio>

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

struct Found {
    const IMAGE_IMPORT_DESCRIPTOR* d = nullptr;
    IMAGE_THUNK_DATA* t = nullptr;
};

static Found find(const uint8_t* base, const char* fn) {
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + at); d->Name; ++d)
        for (auto t = reinterpret_cast<IMAGE_THUNK_DATA*>(const_cast<uint8_t*>(base) + d->FirstThunk); t->u1.Function; ++t) {
            const char* name = importhook::importName(base, *d, t);
            if (name && std::strcmp(name, fn) == 0) return {d, t};
        }
    return {};
}

int main() {
    volatile SHORT used = GetAsyncKeyState(VK_F24);  // the import
    (void)used;
    HMODULE self = GetModuleHandleW(nullptr);
    auto base = reinterpret_cast<const uint8_t*>(self);
    const auto real = reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAsyncKeyState"));
    const Found f = find(base, "GetAsyncKeyState");
    check(f.t != nullptr, "the import is found by its name");
    if (!f.t) return 1;
    const auto takes = [&](const char* fn) { return importhook::takes(base, *f.d, f.t, real, fn, self); };
    check(takes("GetAsyncKeyState"), "user32's function is taken");

    HMODULE old = LoadLibraryA(OLD_CLIENT);
    check(old != nullptr, "the older vimp.asi loads");
    if (!old) return 1;
    const ULONG_PTR before = f.t->u1.Function;
    DWORD prot = 0;
    VirtualProtect(&f.t->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &prot);
    f.t->u1.Function = reinterpret_cast<ULONG_PTR>(GetProcAddress(old, "oldHook"));
    check(f.t->u1.Function && takes("GetAsyncKeyState"), "one an older vimp.asi holds is taken over");
    check(!takes("GetRawInputData"), "only for its own function");
    check(!importhook::takes(base, *f.d, f.t, real, "GetAsyncKeyState", old), "our own hook is not taken again");
    f.t->u1.Function = reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetTickCount"));
    check(!takes("GetAsyncKeyState"), "another program's hook is left alone");
    f.t->u1.Function = before;
    VirtualProtect(&f.t->u1.Function, sizeof(ULONG_PTR), prot, &prot);

    check(importhook::isClientName(L"C:\\Temp\\ViceHook\\1-2\\VIMP.asi") && !importhook::isClientName(L"C:\\vodka.exe"),
          "a copy of ours is told by its name");
    HMODULE w = GetModuleHandleW(L"win32u.dll");
    check(w && GetProcAddress(w, "NtUserGetAsyncKeyState"), "win32u answers for the keys (the F8 console's clicks)");
    std::printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
