// A Windows-only synthetic CEF OSR preview. No game, resource IPC, or network debug port.
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <utility>

#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_render_handler.h"
#include "include/cef_sandbox_win.h"
#include "include/wrapper/cef_helpers.h"

// windowsx.h defines GetNextSibling as a macro; parse CEF DOM headers first.
#include <windowsx.h>
#include "bgra.h"

namespace {
constexpr UINT kClose = WM_APP + 10;
constexpr UINT_PTR kSmokeTimer = 1;
constexpr wchar_t kWindowClass[] = L"VimpNuiCefPreview";
constexpr char kPage[] =
    "data:text/html,<!doctype html><meta charset=utf-8><title>VI:MP NUI CEF preview</title>"
    "<style>html{background:%23192536;color:%23fff;font:18px system-ui}"
    "body{margin:0;padding:40px}i{position:fixed;left:0;top:0;width:18px;height:18px;background:%23ed6137}"
    "main{max-width:660px}button,input,select{font:inherit;padding:8px;margin:4px}"
    "kbd{padding:2px 8px;border:1px solid white}output{display:block;padding:12px}</style>"
    "<i></i><main><h1>Chromium NUI preview</h1><p>Local and synthetic. Press <kbd>F12</kbd> "
    "to inspect DOM, record Performance or capture a Memory profile.</p>"
    "<input placeholder='Type here'><select><option>Test popup</option><option>Second option</option></select>"
    "<button onclick=\"let o=document.querySelector('output');o.value=performance.now().toFixed(1)+' ms';"
    "console.log('NUI sample click',o.value)\">Log sample</button><output>Ready</output>"
    "<p>Resize this window to exercise the off-screen surface.</p></main>";

struct Report {
    bool smoke = false;
    bool paint = false;
    bool closed = false;
    bool loop_started = false;
    bool loop_finished = false;
    int width = 0;
    int height = 0;
    int frames = 0;
    ULONGLONG started = 0;
    ULONGLONG elapsed = 0;
    std::wstring file;
    const char* error = nullptr;

    int finish() const {
        const bool pass = !error && (!smoke || (paint && closed));
        if (!file.empty()) {
            std::ofstream out(std::filesystem::path(file), std::ios::binary | std::ios::trunc);
            out << "{\"pass\":" << (pass ? "true" : "false")
                << ",\"marker_painted\":" << (paint ? "true" : "false")
                << ",\"browser_closed\":" << (closed ? "true" : "false")
                << ",\"width\":" << width << ",\"height\":" << height
                << ",\"frames\":" << frames << ",\"marker_ms\":" << elapsed
                << ",\"error\":\"" << (error ? error : "") << "\"}\n";
            out.flush();
            if (!out) return 2;
        }
        return pass ? 0 : 1;
    }
};

Report args() {
    Report result;
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return result;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg(argv[i]);
        constexpr wchar_t kPrefix[] = L"--smoke-report=";
        if (arg == L"--smoke") result.smoke = true;
        else if (arg.rfind(kPrefix, 0) == 0) result.file = arg.substr(std::size(kPrefix) - 1);
    }
    LocalFree(argv);
    return result;
}

class Preview final : public CefClient, public CefLifeSpanHandler, public CefRenderHandler {
public:
    Preview(HINSTANCE instance, Report& report) : instance_(instance), report_(report) {}

    void Start() {
        CEF_REQUIRE_UI_THREAD();
        WNDCLASSW cls{};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = instance_;
        cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
        cls.lpszClassName = kWindowClass;
        if (!RegisterClassW(&cls)) return Failed("register_window");
        hwnd_ = CreateWindowExW(0, kWindowClass, L"VI:MP Chromium NUI preview (F12: DevTools)",
                                 WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 930, 560,
                                 nullptr, nullptr, instance_, this);
        if (!hwnd_) return Failed("create_window");
        if (!report_.smoke) ShowWindow(hwnd_, SW_SHOW);
        if (report_.smoke && !SetTimer(hwnd_, kSmokeTimer, 20000, nullptr)) return Failed("create_timer");
        CefWindowInfo info;
        info.SetAsWindowless(hwnd_);
        info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
        CefBrowserSettings settings;
        settings.windowless_frame_rate = 30;
        if (!CefBrowserHost::CreateBrowser(info, this, kPage, settings, nullptr, nullptr)) {
            return Failed("create_browser");
        }
    }

    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }

    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
        CEF_REQUIRE_UI_THREAD();
        const auto id = browser->GetIdentifier();
        open_.insert(id);
        if (!main_created_) {
            main_created_ = true;
            browser_ = browser;
            if (!report_.smoke) browser->GetHost()->SetFocus(GetFocus() == hwnd_);
        }
        if (closing_) browser->GetHost()->CloseBrowser(true);
    }

    void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
        CEF_REQUIRE_UI_THREAD();
        open_.erase(browser->GetIdentifier());
        if (browser_ && browser_->IsSame(browser)) {
            browser_ = nullptr;
            report_.closed = true;
        }
        if (report_.closed && open_.empty()) Finish();
    }

    void GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) override {
        RECT area{};
        GetClientRect(hwnd_, &area);
        // The standalone preview runs at logical scale 1. The in-game DPI mapping is not claimed here.
        rect = CefRect(0, 0, std::clamp(static_cast<int>(area.right), 1, 1920),
                            std::clamp(static_cast<int>(area.bottom), 1, 1080));
    }

    void OnPopupShow(CefRefPtr<CefBrowser>, bool show) override {
        if (staging_.set_popup_visible(show)) InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void OnPopupSize(CefRefPtr<CefBrowser>, const CefRect& r) override {
        if (staging_.set_popup_bounds(vimp::nui::BgraRect{r.x, r.y, r.width, r.height})) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&,
                 const void* buffer, int width, int height) override {
        CEF_REQUIRE_UI_THREAD();
        if (type == PET_POPUP) {
            if (staging_.set_popup(buffer, width, height)) InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (!staging_.set_view(buffer, width, height)) return;
        ++report_.frames;
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (report_.paint || width < 9 || height < 9) return;
        const auto& bgra = staging_.pixels();
        const size_t pos = (static_cast<size_t>(width) * 8 + 8) * 4;
        if (bgra[pos] != 0x37 || bgra[pos + 1] != 0x61 || bgra[pos + 2] != 0xed ||
            bgra[pos + 3] != 0xff) return;
        report_.paint = true;
        report_.width = width;
        report_.height = height;
        report_.elapsed = GetTickCount64() - report_.started;
        if (report_.smoke) PostMessageW(hwnd_, kClose, 0, 0);
    }

private:
    void Finish() {
        if (hwnd_) {
            KillTimer(hwnd_, kSmokeTimer);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        // OnContextInitialized can execute before CefRunMessageLoop starts.
        report_.loop_finished = true;
        if (report_.loop_started) CefQuitMessageLoop();
    }

    void Failed(const char* why) {
        report_.error = why;
        Finish();
    }

    void Close() {
        if (closing_) return;
        closing_ = true;
        if (browser_) {
            browser_->GetHost()->CloseDevTools();
            browser_->GetHost()->CloseBrowser(true);
        }
    }

    static uint32_t Modifiers() {
        uint32_t mask = 0;
        if (GetKeyState(VK_SHIFT) < 0) mask |= EVENTFLAG_SHIFT_DOWN;
        if (GetKeyState(VK_CONTROL) < 0) mask |= EVENTFLAG_CONTROL_DOWN;
        if (GetKeyState(VK_MENU) < 0) mask |= EVENTFLAG_ALT_DOWN;
        if (GetKeyState(VK_LBUTTON) < 0) mask |= EVENTFLAG_LEFT_MOUSE_BUTTON;
        if (GetKeyState(VK_MBUTTON) < 0) mask |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
        if (GetKeyState(VK_RBUTTON) < 0) mask |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
        return mask;
    }

    LRESULT Handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto host = browser_ ? browser_->GetHost() : nullptr;
        switch (msg) {
        case WM_CLOSE: case kClose:
            Close();
            return 0;
        case WM_TIMER:
            if (w == kSmokeTimer) {
                report_.error = "smoke_timeout";
                KillTimer(hwnd, kSmokeTimer);
                Close();
                return 0;
            }
            break;
        case WM_SIZE:
            if (host && w != SIZE_MINIMIZED) host->WasResized();
            return 0;
        case WM_SETFOCUS: case WM_KILLFOCUS:
            if (host) host->SetFocus(msg == WM_SETFOCUS);
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rect{};
            GetClientRect(hwnd, &rect);
            FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if (!staging_.pixels().empty()) {
                BITMAPINFO bitmap{};
                bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bitmap.bmiHeader.biWidth = staging_.width();
                bitmap.bmiHeader.biHeight = -staging_.height();
                bitmap.bmiHeader.biPlanes = 1;
                bitmap.bmiHeader.biBitCount = 32;
                bitmap.bmiHeader.biCompression = BI_RGB;
                SetDIBitsToDevice(dc, 0, 0, staging_.width(), staging_.height(), 0, 0, 0,
                                  staging_.height(), staging_.pixels().data(), &bitmap, DIB_RGB_COLORS);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_SYSCHAR:
            if (w == VK_F12 && (msg == WM_KEYDOWN || msg == WM_KEYUP)) {
                if (msg == WM_KEYUP && host && !report_.smoke) {
                    CefWindowInfo tools;
                    tools.SetAsPopup(hwnd, "VI:MP NUI DevTools");
                    tools.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
                    host->ShowDevTools(tools, this, CefBrowserSettings{}, CefPoint{});
                }
                return 0;
            }
            if (host) {
                CefKeyEvent event;
                event.windows_key_code = static_cast<int>(w);
                event.native_key_code = static_cast<int>(l);
                event.modifiers = Modifiers();
                event.is_system_key = msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP || msg == WM_SYSCHAR;
                if (msg == WM_CHAR || msg == WM_SYSCHAR) {
                    event.type = KEYEVENT_CHAR;
                    event.character = static_cast<char16_t>(w);
                    event.unmodified_character = static_cast<char16_t>(w);
                } else if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
                    event.type = KEYEVENT_KEYUP;
                } else {
                    event.type = KEYEVENT_RAWKEYDOWN;
                }
                host->SendKeyEvent(event);
                if (!event.is_system_key) return 0;
            }
            break;
        case WM_MOUSEMOVE: case WM_MOUSELEAVE: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP:
            if (host) {
                POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                CefMouseEvent event;
                if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) ScreenToClient(hwnd, &pt);
                if (msg == WM_MOUSELEAVE) {
                    GetCursorPos(&pt);
                    ScreenToClient(hwnd, &pt);
                }
                event.x = pt.x;
                event.y = pt.y;
                event.modifiers = Modifiers();
                if (msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE) {
                    if (msg == WM_MOUSEMOVE) {
                        TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                        TrackMouseEvent(&track);
                    }
                    host->SendMouseMoveEvent(event, msg == WM_MOUSELEAVE);
                } else if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
                    const auto delta = GET_WHEEL_DELTA_WPARAM(w);
                    host->SendMouseWheelEvent(event, msg == WM_MOUSEHWHEEL ? delta : 0,
                                                    msg == WM_MOUSEWHEEL ? delta : 0);
                } else {
                    const bool up = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP;
                    const auto button = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) ? MBT_LEFT :
                        (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) ? MBT_MIDDLE : MBT_RIGHT;
                    if (!up) SetFocus(hwnd);
                    host->SendMouseClickEvent(event, button, up, 1);
                }
                return 0;
            }
            break;
        }
        return DefWindowProcW(hwnd, msg, w, l);
    }

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) {
            const auto create = reinterpret_cast<const CREATESTRUCTW*>(l);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Preview*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return self ? self->Handle(hwnd, msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
    }

    HINSTANCE instance_;
    Report& report_;
    HWND hwnd_ = nullptr;
    CefRefPtr<CefBrowser> browser_;
    vimp::nui::BgraStaging staging_;
    std::set<int> open_;
    bool main_created_ = false;
    bool closing_ = false;
    IMPLEMENT_REFCOUNTING(Preview);
};

class App final : public CefApp, public CefBrowserProcessHandler {
public:
    App(HINSTANCE instance, Report& report) : instance_(instance), report_(report) {}
    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }
    void OnContextInitialized() override {
        CefRefPtr<Preview> preview = new Preview(instance_, report_);
        preview->Start();
    }
private:
    HINSTANCE instance_;
    Report& report_;
    IMPLEMENT_REFCOUNTING(App);
};
}  // namespace

extern "C" CEF_BOOTSTRAP_EXPORT int RunWinMain(HINSTANCE instance, LPWSTR, int, void* sandbox_info,
                                              cef_version_info_t*) {
    Report report;
    CefMainArgs main_args(instance);
    CefRefPtr<App> app = new App(instance, report);
    const int child = CefExecuteProcess(main_args, app, sandbox_info);
    if (child >= 0) return child;

    report = args();
    report.started = GetTickCount64();
    if (!sandbox_info) {
        report.error = "missing_sandbox";
        return report.finish();
    }
    CefSettings settings;
    settings.windowless_rendering_enabled = true;
    settings.no_sandbox = false;
    settings.command_line_args_disabled = true;
    settings.remote_debugging_port = 0;
    if (!CefInitialize(main_args, settings, app, sandbox_info)) {
        report.error = "cef_initialize";
        return report.finish();
    }
    if (!report.loop_finished) {
        report.loop_started = true;
        CefRunMessageLoop();
    }
    CefShutdown();
    return report.finish();
}
