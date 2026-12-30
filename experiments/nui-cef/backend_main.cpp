// Sandboxed Windows host entry. The official CEF console bootstrap owns the
// sandbox object for this process and every Chromium subprocess.
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include "include/cef_app.h"
#include "include/cef_sandbox_win.h"
#include "cef_host.h"

namespace {
using RunNui = int(__cdecl*)(const VimpCefApiV1*);

int Error(const char* message) {
    std::fprintf(stderr, "VI:MP CEF: %s\n", message);
    return 1;
}

std::filesystem::path AdjacentRuntime() {
    wchar_t exe[32768];
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(sizeof(exe) / sizeof(*exe)));
    if (!length || length == sizeof(exe) / sizeof(*exe)) return {};
    return std::filesystem::path(exe).parent_path() / L"vimp_nui_backend.dll";
}

// Chromium storage is separate from WebView2's profile. A share-denied
// handle prevents two helper/browser processes from selecting the same profile;
// Windows releases this handle on abrupt termination, so there is no stale lock.
class Profile {
public:
    bool Open() {
        wchar_t folder[32768];
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", folder,
                                                     static_cast<DWORD>(sizeof(folder) / sizeof(*folder)));
        if (!length || length >= sizeof(folder) / sizeof(*folder)) return false;
        const std::filesystem::path appdata(folder);
        if (!appdata.is_absolute()) return false;
        root_ = appdata / L"ViMP" / L"nui-cef";
        std::error_code ec;
        std::filesystem::create_directories(root_, ec);
        if (ec) return false;
        guard_ = CreateFileW((root_ / L"vimp-profile.lock").c_str(),
                             GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        return guard_ != INVALID_HANDLE_VALUE;
    }

    const std::filesystem::path& root() const { return root_; }
    ~Profile() {
        if (guard_ != INVALID_HANDLE_VALUE) CloseHandle(guard_);
    }

private:
    std::filesystem::path root_;
    HANDLE guard_ = INVALID_HANDLE_VALUE;
};
}  // namespace

extern "C" CEF_BOOTSTRAP_EXPORT int RunConsoleMain(int, char*[], void* sandbox_info, cef_version_info_t*) {
    const CefMainArgs args(GetModuleHandleW(nullptr));
    auto app = VimpCefApp();
    const int subprocess = CefExecuteProcess(args, app, sandbox_info);
    if (subprocess >= 0) return subprocess;
    if (!sandbox_info) return Error("missing sandbox bootstrap");

    const auto runtime = AdjacentRuntime();
    // Do not search the working directory or PATH for native code.
    const HMODULE rust = runtime.empty() ? nullptr :
        LoadLibraryExW(runtime.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rust) return Error("could not load the adjacent vimp_nui_backend.dll");
    const auto run = reinterpret_cast<RunNui>(GetProcAddress(rust, "vimp_nui_backend_run"));
    if (!run) return Error("Rust NUI entry was not exported");

    Profile profile;
    if (!profile.Open()) return Error("Chromium profile is already in use or unavailable");
    CefSettings settings;
    settings.no_sandbox = false;
    settings.command_line_args_disabled = true;
    settings.windowless_rendering_enabled = true;
    settings.multi_threaded_message_loop = true;  // Tao owns this thread's Win32 loop.
    settings.remote_debugging_port = 0;            // Local DevTools does not open a port.
    CefString(&settings.root_cache_path) = profile.root().wstring();
    CefString(&settings.cache_path) = (profile.root() / L"profile").wstring();
    CefString(&settings.log_file) = (profile.root() / L"cef.log").wstring();

    int code = 1;
    if (CefInitialize(args, settings, app, sandbox_info)) {
        // Rust must close all browser hosts before returning; CEF shutdown
        // remains on the same thread that called CefInitialize.
        code = run(VimpCefApi());
        if (!VimpCefAllBrowsersClosed()) {
            Error("browser shutdown timed out; stopping this helper with its callback code still loaded");
            std::fflush(stderr);
            // Do not run DLL teardown with live CEF callbacks.
            TerminateProcess(GetCurrentProcess(), 1);
            ExitProcess(1);
        }
        CefShutdown();
    } else {
        code = Error("CefInitialize failed");
    }
    // Intentionally keep the companion loaded until process exit.
    return code;
}
