// The 2D overlay the client draws with (drawRect / drawText / drawImage) and the
// notifications (showNotification).
//
// GTA VI's scripts have no drawing natives (its UI is data-bound), so VI:MP
// draws on its own: a click-through, layered, topmost window owned by the
// window the player is looking at, painted with Direct2D/DirectWrite into a
// premultiplied DIB and shown with UpdateLayeredWindow. VIctory and larp run
// borderless (never exclusive full screen), so the window shows above the game.
// It is hidden whenever the draw list is empty, so it costs nothing while no
// menu is open.
//
// Which window it covers is decided every time, not once: the foreground
// window, when it belongs to this process. (It used to pick the biggest window
// once at start and show only while that one stayed in front, so a game that
// swaps its window, or has a second big one, in full screen never showed it.)
// When another program is in front (alt-tab, a second monitor) it keeps
// covering the game's window, no longer topmost but just above the game, so
// what is drawn stays on the game and under whatever covers it. A file
// named overlay-focus-only.txt in the client's data folder brings back hiding it then.
//
// A repaint touches only the part of the picture that changed (the boxes of
// what was drawn before and of what is drawn now), and hands Windows only that
// part, so a name tag that follows the camera costs a few small rectangles a
// frame instead of the whole window; text formats are made once per size.
// Where Direct2D cannot draw into a DIB (it needs a Direct3D 10 device, which the game layers for Macs do not give),
// the same list is painted in memory with GDI's text (paintSoft).
// It works in physical pixels (per-monitor DPI), so it lines up on any monitor,
// and it logs what it picked, where it was placed and, while hidden, why.
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "internal.h"
#include "host.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace vimp::host {

namespace {

enum Kind { RECT_, TEXT_, IMAGE_ };
struct Item {
    Kind kind;
    float x, y, w, h;  // text: x, y, -, size
    uint32_t rgba;     // image: opacity in the low byte
    int align;         // image: texture id
    std::wstring str;
    bool operator==(const Item& o) const {
        return kind == o.kind && x == o.x && y == o.y && w == o.w && h == o.h && rgba == o.rgba && align == o.align &&
               str == o.str;
    }
};

std::mutex g_lock;
std::vector<Item> g_building;   // script thread
std::vector<Item> g_published;  // read by the overlay thread
bool g_dirty;
HANDLE g_wake;

// Textures: paths from loadTexture (any thread), decoded on the overlay thread.
struct Pixels {
    int w = 0, h = 0;
    std::vector<uint32_t> bgra;  // premultiplied
};
struct Texture {
    std::wstring path;
    ID2D1Bitmap* bitmap = nullptr;   // with Direct2D
    std::shared_ptr<Pixels> pixels;  // without
    bool failed = false;
};
std::mutex g_texLock;
std::vector<Texture> g_textures;

struct Toast {
    std::wstring text;
    ULONGLONG until;
};
std::mutex g_toastLock;
std::vector<Toast> g_toasts;
constexpr ULONGLONG kToastMs = 4500, kFadeMs = 400;

std::wstring wide(const char* utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring s(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, s.data(), n);
    return s;
}

// ---- Which window to cover -------------------------------------------------------------------------

enum class Why { Ok, NothingToDraw, NoForeground, OtherProcess, OwnWindow, Hidden, Minimized, Small };

bool ownClass(HWND h) {
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return wcscmp(cls, L"ConsoleWindowClass") == 0 || wcscmp(cls, L"VimpOverlay") == 0;
}

// A window of this process the overlay can cover: there, shown, not minimized, big enough to be the game.
bool coverable(HWND h) {
    if (!h || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || ownClass(h)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return false;
    RECT cr{};
    GetClientRect(h, &cr);
    return cr.right >= 320 && cr.bottom >= 180;
}

BOOL CALLBACK biggestOwn(HWND h, LPARAM best) {
    auto* b = reinterpret_cast<std::pair<HWND, long long>*>(best);
    if (!coverable(h)) return TRUE;
    RECT cr{};
    GetClientRect(h, &cr);
    long long area = static_cast<long long>(cr.right) * cr.bottom;
    if (area > b->second) *b = {h, area};
    return TRUE;
}

bool focusOnly() {
    static const bool on =
        GetFileAttributesW((hostDir() + L"\\overlay-focus-only.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    return on;
}

// The window to draw over right now: the one in front, if it is one of this process's (`front` true). While a
// small window of ours (a dialog) is in front, the last one stays. While another program is in front, the game's
// window still (the last one, else this process's biggest), with `front` false: the overlay then sits just above
// it instead of above everything. Null, with the reason, when there is nothing of ours to cover.
HWND pickTarget(HWND last, Why* why, bool* front) {
    *front = false;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    const bool ours = fg && pid == GetCurrentProcessId();
    if (!fg) *why = Why::NoForeground;
    else if (!ours) *why = Why::OtherProcess;
    else if (ownClass(fg)) *why = Why::OwnWindow;
    else if (!IsWindowVisible(fg)) *why = Why::Hidden;
    else if (IsIconic(fg)) *why = Why::Minimized;
    else if (!coverable(fg)) *why = Why::Small;
    else { *why = Why::Ok; *front = true; return fg; }
    if (ours && *why == Why::Small && coverable(last)) { *why = Why::Ok; *front = true; return last; }
    if (focusOnly()) return nullptr;
    HWND keep = coverable(last) ? last : nullptr;
    if (!keep) {
        std::pair<HWND, long long> best{nullptr, 0};
        EnumWindows(biggestOwn, reinterpret_cast<LPARAM>(&best));
        keep = best.first;
    }
    if (!keep) return nullptr;
    *front = ours;  // a window of ours we do not cover is in front (the console): still ours, stay on top
    *why = Why::Ok;
    return keep;
}

// Where the overlay goes in the window order: above everything while the game is in front; otherwise just above
// the game's window, so a program in front of the game covers it too.
void stack(HWND overlay, HWND target, bool front) {
    const UINT f = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    if (front || (GetWindowLongW(target, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, f);
        return;
    }
    if (GetWindowLongW(overlay, GWL_EXSTYLE) & WS_EX_TOPMOST) SetWindowPos(overlay, HWND_NOTOPMOST, 0, 0, 0, 0, f);
    HWND above = GetWindow(target, GW_HWNDPREV);
    if (above == overlay) return;  // already right above it
    SetWindowPos(overlay, above ? above : HWND_TOP, 0, 0, 0, 0, f);
}

UINT dpiOf(HWND h) {
    using Fn = UINT(WINAPI*)(HWND);
    static Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    return fn && h ? fn(h) : 0;
}

// What is in front, for the log: window, class, size, and the program it belongs to.
void describeForeground(char* out, size_t n) {
    HWND fg = GetForegroundWindow();
    if (!fg) { snprintf(out, n, "no window"); return; }
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    wchar_t cls[64] = {}, exe[MAX_PATH] = {};
    GetClassNameW(fg, cls, 64);
    if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        DWORD len = MAX_PATH;
        if (QueryFullProcessImageNameW(ph, 0, exe, &len)) {
            wchar_t* slash = wcsrchr(exe, L'\\');
            if (slash) wmemmove(exe, slash + 1, wcslen(slash));
        }
        CloseHandle(ph);
    }
    RECT wr{};
    GetWindowRect(fg, &wr);
    snprintf(out, n, "window %p, class %ls, %ldx%ld, process %lu %ls (this game is %lu)", static_cast<void*>(fg), cls,
             wr.right - wr.left, wr.bottom - wr.top, static_cast<unsigned long>(pid), exe,
             static_cast<unsigned long>(GetCurrentProcessId()));
}

const char* whyText(Why w) {
    switch (w) {
        case Why::NoForeground: return "no window is in front";
        case Why::OtherProcess: return "another program's window is in front";
        case Why::OwnWindow: return "VI:MP's own console or overlay window is in front";
        case Why::Hidden: return "the window in front is not visible";
        case Why::Minimized: return "the window in front is minimized";
        case Why::Small: return "the window in front is too small to be the game";
        default: return "";
    }
}

// Physical pixels, so the overlay covers the window exactly on any monitor and at any scaling: coordinates the
// window reports to a DPI-unaware thread are scaled by the main monitor's setting, and on a second monitor with
// another scaling they land somewhere else. A file named overlay-legacy-dpi.txt in the client's data folder turns this off.
bool setPerMonitorDpi() {
    if (GetFileAttributesW((hostDir() + L"\\overlay-legacy-dpi.txt").c_str()) != INVALID_FILE_ATTRIBUTES) {
        hostLog("overlay: overlay-legacy-dpi.txt found, the overlay keeps the old DPI handling");
        return false;
    }
    using Fn = HANDLE(WINAPI*)(HANDLE);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    return fn && fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4))) != nullptr;
}

// No owner (0.3.4, #47): an owner on another thread attaches the two threads' input, and the game was greyed out as
// "not responding" while this thread painted. Topmost keeps it above the game; it's hidden when the game isn't in view.
HWND makeOverlay(HINSTANCE inst) {
    const DWORD ex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
    HWND w = CreateWindowExW(ex, L"VimpOverlay", L"VI:MP overlay", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    if (!w) hostLog("overlay: could not create the window (error %lu)", static_cast<unsigned long>(GetLastError()));
    return w;
}

// One line about where the overlay went: the window it covers, its monitor, and where Windows really put it.
void logPlacement(const char* what, HWND target, HWND overlay, POINT org, int w, int h) {
    wchar_t cls[64] = {};
    GetClassNameW(target, cls, 64);
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &mi);
    RECT ow{};
    GetWindowRect(overlay, &ow);
    const bool off = ow.left != org.x || ow.top != org.y || ow.right - ow.left != w || ow.bottom - ow.top != h;
    hostLog("overlay: %s window %p (class %ls, %dx%d at %ld,%ld, monitor %ldx%ld at %ld,%ld, dpi %u, style 0x%08lX); overlay "
          "%ldx%ld at %ld,%ld, %s%s",
          what, static_cast<void*>(target), cls, w, h, org.x, org.y, mi.rcMonitor.right - mi.rcMonitor.left,
          mi.rcMonitor.bottom - mi.rcMonitor.top, mi.rcMonitor.left, mi.rcMonitor.top, dpiOf(target),
          static_cast<unsigned long>(GetWindowLongW(target, GWL_STYLE)), ow.right - ow.left, ow.bottom - ow.top, ow.left,
          ow.top, IsWindowVisible(overlay) ? "visible" : "NOT visible", off ? ", NOT where it was asked to go" : "");
}

D2D1_COLOR_F colour(uint32_t rgba) {
    return D2D1::ColorF(((rgba >> 24) & 0xFF) / 255.f, ((rgba >> 16) & 0xFF) / 255.f, ((rgba >> 8) & 0xFF) / 255.f,
                        (rgba & 0xFF) / 255.f);
}

// The image file at `path` as premultiplied BGRA, or null. The caller releases it.
IWICFormatConverter* openImage(IWICImagingFactory* wic, const std::wstring& path) {
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = wic && SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                        WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeMedianCut));
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (!ok && conv) {
        conv->Release();
        conv = nullptr;
    }
    return conv;
}

ID2D1Bitmap* decode(ID2D1RenderTarget* rt, IWICImagingFactory* wic, const std::wstring& path) {
    ID2D1Bitmap* bmp = nullptr;
    if (IWICFormatConverter* image = openImage(wic, path)) {
        rt->CreateBitmapFromWicBitmap(image, nullptr, &bmp);
        image->Release();
    }
    return bmp;
}

ID2D1Bitmap* texture(ID2D1RenderTarget* rt, IWICImagingFactory* wic, int id) {
    std::wstring path;
    {
        std::lock_guard<std::mutex> lock(g_texLock);
        if (id < 0 || id >= static_cast<int>(g_textures.size())) return nullptr;
        auto& t = g_textures[id];
        if (t.bitmap || t.failed) return t.bitmap;
        path = t.path;
    }
    ID2D1Bitmap* bmp = decode(rt, wic, path);
    if (!bmp) hostLog("overlay: could not decode texture %d", id);
    std::lock_guard<std::mutex> lock(g_texLock);
    g_textures[id].bitmap = bmp;
    g_textures[id].failed = !bmp;
    return bmp;
}

// Text formats, made once per size and alignment (making one for each text of each repaint cost more than
// drawing it).
std::map<std::pair<int, int>, IDWriteTextFormat*> g_formats;

IDWriteTextFormat* format(IDWriteFactory* dw, float px, int align) {
    auto key = std::make_pair(static_cast<int>(px * 8.f + 0.5f), align);
    const bool mono = (align & kMonoText) != 0;
    align &= ~kMonoText;
    auto it = g_formats.find(key);
    if (it != g_formats.end()) return it->second;
    if (g_formats.size() > 96) {
        for (auto& f : g_formats) f.second->Release();
        g_formats.clear();
    }
    IDWriteTextFormat* fmt = nullptr;
    if (FAILED(dw->CreateTextFormat(mono ? L"Consolas" : L"Segoe UI", nullptr,
                                    mono ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, key.first / 8.f, L"en-us", &fmt)))
        return nullptr;
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    fmt->SetTextAlignment(align == 1   ? DWRITE_TEXT_ALIGNMENT_CENTER
                          : align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                       : DWRITE_TEXT_ALIGNMENT_LEADING);
    g_formats[key] = fmt;
    return fmt;
}

// The pixels an item can touch on a w x h picture, with a margin. Text is measured generously (a full em per
// character), images without a height take their bitmap's shape, or the rest of the picture if not decoded yet.
RECT boundsOf(const Item& it, int w, int h) {
    float l = it.x * w, t = it.y * h, r = l, b = t;
    if (it.kind == RECT_) {
        r = (it.x + it.w) * w;
        b = (it.y + it.h) * h;
    } else if (it.kind == IMAGE_) {
        r = l + it.w * w;
        if (it.h > 0) {
            b = t + it.h * h;
        } else {
            b = static_cast<float>(h);
            std::lock_guard<std::mutex> lock(g_texLock);
            if (it.align >= 0 && it.align < static_cast<int>(g_textures.size())) {
                const Texture& tex = g_textures[it.align];
                D2D1_SIZE_F sz{0, 0};
                if (tex.bitmap) sz = tex.bitmap->GetSize();
                else if (tex.pixels) sz = {static_cast<float>(tex.pixels->w), static_cast<float>(tex.pixels->h)};
                if (sz.width > 0) b = t + it.w * w * sz.height / sz.width;
            }
        }
    } else {
        float px = std::max(6.f, it.h * h);
        float span = px * (static_cast<float>(it.str.size()) + 2.f);
        const int side = it.align & ~kMonoText;
        if (side == 1) { l -= span * 0.5f; r = l + span; }
        else if (side == 2) { l -= span; }
        else { r = l + span; }
        b = t + px * 2.f;
    }
    if (r < l) std::swap(l, r);
    if (b < t) std::swap(t, b);
    RECT out{static_cast<LONG>(std::floor(l)) - 4, static_cast<LONG>(std::floor(t)) - 4,
             static_cast<LONG>(std::ceil(r)) + 4, static_cast<LONG>(std::ceil(b)) + 4};
    return out;
}

// The part of a w x h picture that two draw lists can differ in. `full` when it is most of the picture anyway.
RECT changedPart(const std::vector<Item>& before, const std::vector<Item>& now, int w, int h, bool* full) {
    RECT u{w, h, 0, 0};
    auto add = [&](const std::vector<Item>& list) {
        for (auto& it : list) {
            RECT r = boundsOf(it, w, h);
            u.left = std::min(u.left, r.left);
            u.top = std::min(u.top, r.top);
            u.right = std::max(u.right, r.right);
            u.bottom = std::max(u.bottom, r.bottom);
        }
    };
    add(before);
    add(now);
    u.left = std::max<LONG>(u.left, 0);
    u.top = std::max<LONG>(u.top, 0);
    u.right = std::min<LONG>(u.right, w);
    u.bottom = std::min<LONG>(u.bottom, h);
    if (u.right <= u.left || u.bottom <= u.top) u = RECT{0, 0, std::min(w, 8), std::min(h, 8)};
    long long area = static_cast<long long>(u.right - u.left) * (u.bottom - u.top);
    *full = area * 10 > static_cast<long long>(w) * h * 6;
    if (*full) u = RECT{0, 0, w, h};
    return u;
}

// Paints a draw list for a w x h picture (between BeginDraw and EndDraw) on a target that holds the part of it
// starting at (ox, oy).
void paint(ID2D1RenderTarget* rt, IDWriteFactory* dw, IWICImagingFactory* wic, const std::vector<Item>& items, int w,
           int h, int ox, int oy) {
    rt->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(-ox), static_cast<float>(-oy)));
    rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    ID2D1SolidColorBrush* brush = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush);
    if (!brush) return;
    for (auto& it : items) {
        if (it.kind == IMAGE_) {
            ID2D1Bitmap* bmp = texture(rt, wic, it.align);
            if (!bmp) continue;
            D2D1_SIZE_F sz = bmp->GetSize();
            float x = it.x * w, y = it.y * h, bw = it.w * w;
            float bh = it.h > 0 ? it.h * h : sz.width > 0 ? bw * sz.height / sz.width : 0;
            rt->DrawBitmap(bmp, D2D1::RectF(x, y, x + bw, y + bh), (it.rgba & 0xFF) / 255.f,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            continue;
        }
        brush->SetColor(colour(it.rgba));
        if (it.kind == RECT_) {
            rt->FillRectangle(D2D1::RectF(it.x * w, it.y * h, (it.x + it.w) * w, (it.y + it.h) * h), brush);
            continue;
        }
        float px = std::max(6.f, it.h * h);
        IDWriteTextFormat* fmt = format(dw, px, it.align);
        if (!fmt) continue;
        float x = it.x * w, y = it.y * h, span = static_cast<float>(w);
        const int side = it.align & ~kMonoText;
        D2D1_RECT_F box = side == 1   ? D2D1::RectF(x - span, y, x + span, y + px * 2)
                          : side == 2 ? D2D1::RectF(x - span, y, x, y + px * 2)
                                          : D2D1::RectF(x, y, x + span, y + px * 2);
        rt->DrawText(it.str.c_str(), static_cast<UINT32>(it.str.size()), fmt, box, brush);
    }
    brush->Release();
}

// ---- The same picture without Direct2D -------------------------------------------------------------

// A picture in memory: w x h premultiplied BGRA pixels, top row first.
struct Canvas {
    uint32_t* bits;
    int w, h;
};

int pixel(float v) { return static_cast<int>(std::lround(std::clamp(v, -32768.f, 32768.f))); }

// `s` (premultiplied) over what is there, `cover` of 255 of it.
void blend(uint32_t& d, uint32_t s, uint32_t cover) {
    const uint32_t keep = 255 - ((s >> 24) * cover + 127) / 255;
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const uint32_t v = (((s >> shift) & 0xFF) * cover + ((d >> shift) & 0xFF) * keep + 127) / 255;
        out |= std::min(v, 255u) << shift;
    }
    d = out;
}

uint32_t premultiplied(uint32_t rgba) {
    const uint32_t a = rgba & 0xFF;
    auto part = [&](int shift) { return (((rgba >> shift) & 0xFF) * a + 127) / 255; };
    return a << 24 | part(24) << 16 | part(16) << 8 | part(8);
}

std::shared_ptr<Pixels> softTexture(IWICImagingFactory* wic, int id) {
    std::wstring path;
    {
        std::lock_guard<std::mutex> lock(g_texLock);
        if (id < 0 || id >= static_cast<int>(g_textures.size())) return nullptr;
        auto& t = g_textures[id];
        if (t.pixels || t.failed) return t.pixels;
        path = t.path;
    }
    std::shared_ptr<Pixels> px;
    if (IWICFormatConverter* image = openImage(wic, path)) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(image->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
            px = std::make_shared<Pixels>();
            px->w = static_cast<int>(w);
            px->h = static_cast<int>(h);
            px->bgra.resize(static_cast<size_t>(w) * h);
            if (FAILED(image->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(px->bgra.data())))) px.reset();
        }
        image->Release();
    }
    if (!px) hostLog("overlay: could not decode texture %d", id);
    std::lock_guard<std::mutex> lock(g_texLock);
    g_textures[id].pixels = px;
    g_textures[id].failed = !px;
    return px;
}

void softImage(const Canvas& c, const RECT& clip, const Pixels& px, float x, float y, float w, float h, uint32_t opacity) {
    if (!(w > 0) || !(h > 0)) return;
    const int x0 = std::max<int>(clip.left, pixel(x)), x1 = std::min<int>(clip.right, pixel(x + w));
    const int y0 = std::max<int>(clip.top, pixel(y)), y1 = std::min<int>(clip.bottom, pixel(y + h));
    for (int row = y0; row < y1; row++) {
        const float v = std::clamp((row + 0.5f - y) / h * px.h - 0.5f, 0.f, px.h - 1.f);
        const int va = static_cast<int>(v), vb = std::min(va + 1, px.h - 1);
        const uint32_t fv = static_cast<uint32_t>((v - va) * 256.f);
        for (int col = x0; col < x1; col++) {
            const float u = std::clamp((col + 0.5f - x) / w * px.w - 0.5f, 0.f, px.w - 1.f);
            const int ua = static_cast<int>(u), ub = std::min(ua + 1, px.w - 1);
            const uint32_t fu = static_cast<uint32_t>((u - ua) * 256.f);
            const uint32_t *top = &px.bgra[static_cast<size_t>(va) * px.w], *low = &px.bgra[static_cast<size_t>(vb) * px.w];
            uint32_t s = 0;
            for (int shift = 0; shift < 32; shift += 8) {
                auto at = [&](uint32_t p) { return (p >> shift) & 0xFF; };
                const uint32_t a = at(top[ua]) * (256 - fu) + at(top[ub]) * fu, b = at(low[ua]) * (256 - fu) + at(low[ub]) * fu;
                s |= ((a * (256 - fv) + b * fv + 32768) >> 16) << shift;
            }
            blend(c.bits[static_cast<size_t>(row) * c.w + col], s, opacity);
        }
    }
}

// GDI writes no alpha: the text is drawn white on black in a picture of its own, whose brightness is how much of
// each pixel the text covers.
struct SoftText {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP dib = nullptr;
    HGDIOBJ firstBitmap = nullptr, firstFont = GetCurrentObject(dc, OBJ_FONT);
    uint32_t* bits = nullptr;
    int w = 0, h = 0;
    std::map<std::pair<int, bool>, HFONT> fonts;  // by height in pixels, and whether fixed-width

    bool room(int needW, int needH) {
        if (dib && needW <= w && needH <= h) return true;
        const int newW = std::max(needW, w), newH = std::max(needH, h);
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), newW, -newH, 1, 32, BI_RGB};
        void* p = nullptr;
        HBITMAP made = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        if (!made) return false;
        HGDIOBJ was = SelectObject(dc, made);
        if (dib) DeleteObject(dib);
        else firstBitmap = was;
        dib = made;
        bits = static_cast<uint32_t*>(p);
        w = newW;
        h = newH;
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        return true;
    }

    void font(int px, bool mono) {
        const auto key = std::make_pair(px, mono);
        auto it = fonts.find(key);
        if (it == fonts.end()) {
            if (fonts.size() > 96) {
                SelectObject(dc, firstFont);
                for (auto& f : fonts) DeleteObject(f.second);
                fonts.clear();
            }
            HFONT f = CreateFontW(-px, 0, 0, 0, mono ? FW_NORMAL : FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                  mono ? FIXED_PITCH | FF_MODERN : DEFAULT_PITCH | FF_SWISS, mono ? L"Consolas" : L"Segoe UI");
            it = fonts.emplace(key, f).first;
        }
        SelectObject(dc, it->second);
    }

    void draw(const Canvas& c, const RECT& clip, const std::wstring& str, float x, float y, float size, int align, uint32_t rgba) {
        if (str.empty()) return;
        font(std::clamp(pixel(size), 1, 1024), (align & kMonoText) != 0);
        align &= ~kMonoText;
        const UINT how = DT_NOPREFIX | DT_NOCLIP | (align == 1 ? DT_CENTER : align == 2 ? DT_RIGHT : DT_LEFT);
        RECT box{0, 0, 0, 0};
        DrawTextW(dc, str.c_str(), static_cast<int>(str.size()), &box, how | DT_CALCRECT);
        const int left = pixel(align == 1 ? x - box.right * 0.5f : align == 2 ? x - box.right : x), top = pixel(y);
        // A margin: letters can reach a little out of their box.
        RECT on{left - 4, top - 4, left + box.right + 4, top + box.bottom + 4};
        if (!IntersectRect(&on, &on, &clip)) return;
        const int tw = on.right - on.left, th = on.bottom - on.top;
        if (!room(tw, th)) return;
        RECT all{0, 0, tw, th};
        FillRect(dc, &all, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        OffsetRect(&box, left - on.left, top - on.top);
        DrawTextW(dc, str.c_str(), static_cast<int>(str.size()), &box, how);
        GdiFlush();
        const uint32_t s = premultiplied(rgba);
        for (int row = 0; row < th; row++) {
            const uint32_t* from = bits + static_cast<size_t>(row) * w;
            uint32_t* to = c.bits + static_cast<size_t>(on.top + row) * c.w + on.left;
            for (int col = 0; col < tw; col++) {
                const uint32_t p = from[col], cover = std::max({p & 0xFF, (p >> 8) & 0xFF, (p >> 16) & 0xFF});
                if (cover) blend(to[col], s, cover);
            }
        }
    }

    SoftText() = default;
    SoftText(const SoftText&) = delete;
    SoftText& operator=(const SoftText&) = delete;
    ~SoftText() {
        SelectObject(dc, firstFont);
        for (auto& f : fonts) DeleteObject(f.second);
        if (dib) {
            SelectObject(dc, firstBitmap);
            DeleteObject(dib);
        }
        DeleteDC(dc);
    }
};

// paint() without Direct2D: the `part` of the picture, straight into its pixels.
void paintSoft(const Canvas& c, const RECT& part, SoftText& text, IWICImagingFactory* wic, const std::vector<Item>& items) {
    for (LONG row = part.top; row < part.bottom; row++)
        std::fill_n(c.bits + static_cast<size_t>(row) * c.w + part.left, part.right - part.left, 0u);
    for (auto& it : items) {
        const float x = it.x * c.w, y = it.y * c.h;
        if (it.kind == IMAGE_) {
            auto px = softTexture(wic, it.align);
            if (!px) continue;
            const float w = it.w * c.w, h = it.h > 0 ? it.h * c.h : w * px->h / px->w;
            softImage(c, part, *px, x, y, w, h, it.rgba & 0xFF);
        } else if (it.kind == RECT_) {
            RECT r{pixel(x), pixel(y), pixel(x + it.w * c.w), pixel(y + it.h * c.h)};
            // A line thinner than a pixel still shows.
            if (it.w > 0 && r.right == r.left) r.right++;
            if (it.h > 0 && r.bottom == r.top) r.bottom++;
            if (!IntersectRect(&r, &r, &part)) continue;
            const uint32_t s = premultiplied(it.rgba);
            for (LONG row = r.top; row < r.bottom; row++)
                for (LONG col = r.left; col < r.right; col++) blend(c.bits[static_cast<size_t>(row) * c.w + col], s, 255);
        } else {
            text.draw(c, part, it.str, x, y, std::max(6.f, it.h * c.h), it.align, it.rgba);
        }
    }
}

// Direct2D's way to draw into a DIB, or null when this system has none.
ID2D1DCRenderTarget* directTarget(IDWriteFactory** dw) {
    ID2D1Factory* d2d = nullptr;
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
    if (SUCCEEDED(hr))
        hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dw));
    ID2D1DCRenderTarget* rt = nullptr;
    if (SUCCEEDED(hr)) {
        // Software: the picture ends up in a DIB in memory anyway, and a hardware target would render on the GPU and
        // read every repaint back (a 4K frame is 33 MB), competing with the layer's own GPU work for nothing.
        // 96 dpi: one unit is one pixel whatever this thread's DPI awareness (the layout below is in pixels).
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                                  96.f, 96.f);
        hr = d2d->CreateDCRenderTarget(&props, &rt);
        if (FAILED(hr)) {
            props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
            rt = nullptr;
            hr = d2d->CreateDCRenderTarget(&props, &rt);
        }
    }
    if (FAILED(hr) || !rt) {
        hostLog("overlay: no Direct2D DC target (0x%08lX), drawing with GDI", static_cast<unsigned long>(hr));
        return nullptr;
    }
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return rt;
}

DWORD WINAPI overlayThread(void*) {
    const bool perMonitor = setPerMonitorDpi();
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VimpOverlay";
    RegisterClassW(&wc);

    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
        hostLog("overlay: no Windows Imaging Component, images are off");
    IDWriteFactory* dw = nullptr;
    ID2D1DCRenderTarget* rt = directTarget(&dw);
    SoftText softText;

    HWND overlay = nullptr, target = nullptr;
    HDC mem = CreateCompatibleDC(nullptr);
    HBITMAP dib = nullptr;
    void* bits = nullptr;  // the picture's pixels
    int dibW = 0, dibH = 0;
    bool shown = false, front = false;
    std::vector<Item> items, onScreen;  // the list to show, and the one the picture holds now
    Why lastWhy = Why::Ok;
    HWND lastFg = nullptr, placedOn = nullptr;
    POINT placedAt{-32768, -32768};
    int placedW = 0, placedH = 0, placedLogs = 0, routineLogs = 0, oddLogs = 0, failures = 0;
    ULONGLONG raisedAt = 0;
    POINT lastOrg{-32768, -32768};
    hostLog("overlay: ready, covering the window in front (per-monitor DPI %s)", perMonitor ? "on" : "off");

    for (;;) {
        WaitForSingleObject(g_wake, 250);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        bool dirty;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            dirty = g_dirty;
            g_dirty = false;
            if (dirty) items = g_published;
        }
        const ULONGLONG now = GetTickCount64();
        if (items.empty()) lastWhy = Why::Ok;  // the next time a menu can't be seen, say why again

        // Which window to cover, decided every time.
        Why why = Why::NothingToDraw;
        bool wantFront = false;
        HWND want = items.empty() ? nullptr : pickTarget(target, &why, &wantFront);
        if (!want) {
            if (shown) ShowWindow(overlay, SW_HIDE);
            shown = false;
            // Say why the menu can't be seen, once per reason and window in front. Another program being in front is
            // routine (alt-tab), so that is logged a few times only; anything else a few more.
            HWND fgNow = GetForegroundWindow();
            const bool routine = why == Why::OtherProcess || why == Why::NoForeground;
            int& logged = routine ? routineLogs : oddLogs;
            if (!items.empty() && (why != lastWhy || fgNow != lastFg) && logged < (routine ? 5 : 10)) {
                lastWhy = why;
                lastFg = fgNow;
                logged++;
                char fg[320];
                describeForeground(fg, sizeof fg);
                hostLog("overlay: a menu is drawn but not shown: %s (in front: %s)", whyText(why), fg);
            }
            continue;
        }
        if (want != target || !overlay || !IsWindow(overlay)) {
            if (overlay) DestroyWindow(overlay);
            overlay = makeOverlay(wc.hInstance);
            shown = false;
            if (!overlay) { target = nullptr; continue; }
            target = want;
        }
        if (shown && wantFront != front) {
            stack(overlay, target, wantFront);
            raisedAt = now;
            hostLog("overlay: the game is %s, the overlay %s", wantFront ? "in front again" : "no longer in front",
                  wantFront ? "is on top again" : "stays on it, under the window in front");
        }
        front = wantFront;

        RECT cr;
        if (!GetClientRect(target, &cr)) continue;
        POINT org{0, 0};
        ClientToScreen(target, &org);
        int w = std::min<LONG>(cr.right, 16384), h = std::min<LONG>(cr.bottom, 16384);
        if (w <= 0 || h <= 0) continue;
        // Repaint on a new list, on coming back into view, or when the window moved or resized.
        bool moved = org.x != lastOrg.x || org.y != lastOrg.y || w != dibW || h != dibH;
        lastOrg = org;
        if (!dirty && shown && !moved) {
            // Keep it above the game: a window made topmost after this one would otherwise cover it (and, with the
            // game behind another program, keep it right above the game as windows come and go).
            if (now - raisedAt >= 500) {
                stack(overlay, target, front);
                raisedAt = now;
            }
            continue;
        }
        if (w != dibW || h != dibH) {
            if (dib) DeleteObject(dib);
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
            dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!dib) {
                hostLog("overlay: could not make a %dx%d picture (error %lu)", w, h, static_cast<unsigned long>(GetLastError()));
                dibW = dibH = 0;
                continue;
            }
            SelectObject(mem, dib);
            dibW = w;
            dibH = h;
        }
        // Only the part that changed, unless the picture is new, moved, or was not on screen.
        bool full = moved || !shown || !dirty;
        RECT part = full ? RECT{0, 0, w, h} : changedPart(onScreen, items, w, h, &full);
        if (full) part = RECT{0, 0, w, h};
        if (rt) {
            rt->BindDC(mem, &part);
            rt->BeginDraw();
            paint(rt, dw, wic, items, w, h, part.left, part.top);
            rt->EndDraw();
        } else {
            GdiFlush();
            paintSoft({static_cast<uint32_t*>(bits), w, h}, part, softText, wic, items);
        }
        onScreen = items;

        POINT src{0, 0};
        SIZE size{w, h};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UPDATELAYEREDWINDOWINFO info{};
        info.cbSize = sizeof info;
        info.pptDst = &org;
        info.psize = &size;
        info.hdcSrc = mem;
        info.pptSrc = &src;
        info.pblend = &blend;
        info.dwFlags = ULW_ALPHA;
        info.prcDirty = full ? nullptr : &part;
        if (!UpdateLayeredWindowIndirect(overlay, &info)) {
            hostLog("overlay: UpdateLayeredWindow failed (error %lu), making the window again", static_cast<unsigned long>(GetLastError()));
            failures++;
            DestroyWindow(overlay);
            overlay = nullptr;
            target = nullptr;
            shown = false;
            continue;
        }
        failures = 0;
        if (!shown) {
            ShowWindow(overlay, SW_SHOWNOACTIVATE);
            stack(overlay, target, front);
            raisedAt = now;
            shown = true;
            lastWhy = Why::Ok;
        }
        // One line each time it lands somewhere new (another window, a move, a resize), 20 at most.
        if ((target != placedOn || org.x != placedAt.x || org.y != placedAt.y || w != placedW || h != placedH) &&
            placedLogs++ < 20)
            logPlacement("covering", target, overlay, org, w, h);
        placedOn = target;
        placedAt = org;
        placedW = w;
        placedH = h;
    }
}

}  // namespace

void overlayStart() {
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (HANDLE t = CreateThread(nullptr, 0, overlayThread, nullptr, 0, nullptr)) CloseHandle(t);
}

void overlayBeginFrame() { g_building.clear(); }

// Bottom left, newest at the bottom; each fades out at the end.
void overlayToasts() {
    std::lock_guard<std::mutex> lock(g_toastLock);
    ULONGLONG now = GetTickCount64();
    g_toasts.erase(std::remove_if(g_toasts.begin(), g_toasts.end(), [&](const Toast& t) { return now >= t.until; }),
                   g_toasts.end());
    float y = 0.86f;
    for (auto it = g_toasts.rbegin(); it != g_toasts.rend(); ++it, y -= 0.046f) {
        ULONGLONG left = it->until - now;
        float fade = left < kFadeMs ? static_cast<float>(left) / kFadeMs : 1.f;
        auto alpha = [&](uint32_t rgba) { return (rgba & 0xFFFFFF00) | static_cast<uint32_t>((rgba & 0xFF) * fade); };
        g_building.push_back({RECT_, 0.015f, y, 0.30f, 0.040f, alpha(0x0E1118E8), 0, {}});
        g_building.push_back({RECT_, 0.015f, y, 0.004f, 0.040f, alpha(0xFF3E9AFF), 0, {}});
        g_building.push_back({TEXT_, 0.026f, y + 0.009f, 0, 0.019f, alpha(0xF2F2F7FF), 0, it->text});
    }
}

void overlayEndFrame() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_building == g_published) return;  // nothing changed: no repaint
    g_published.swap(g_building);
    g_dirty = true;
    SetEvent(g_wake);
}

void drawRect(float x, float y, float w, float h, uint32_t rgba) {
    if ((rgba & 0xFF) == 0) return;
    g_building.push_back({RECT_, x, y, w, h, rgba, 0, {}});
}

void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align) {
    if (!utf8 || (rgba & 0xFF) == 0) return;
    g_building.push_back({TEXT_, x, y, 0, size, rgba, align, wide(utf8)});
}

int loadTexture(const char* utf8Path) {
    if (!utf8Path) return -1;
    std::wstring p = wide(utf8Path);
    bool relative = p.size() < 2 || (p[1] != L':' && p[0] != L'\\' && p[0] != L'/');
    if (relative) p = hostDir() + L"\\" + p;
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
        hostLog("loadTexture: no file %s", utf8Path);
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_texLock);
    g_textures.push_back({p});
    return static_cast<int>(g_textures.size() - 1);
}

void drawImage(int texture, float x, float y, float w, float h, float opacity) {
    auto a = static_cast<uint32_t>(std::clamp(opacity, 0.f, 1.f) * 255.f + 0.5f);
    if (texture < 0 || a == 0) return;
    g_building.push_back({IMAGE_, x, y, w, h, a, texture, {}});
}

void showNotification(const char* utf8) {
    if (!utf8 || !*utf8) return;
    std::lock_guard<std::mutex> lock(g_toastLock);
    if (g_toasts.size() >= 5) g_toasts.erase(g_toasts.begin());
    g_toasts.push_back({wide(utf8), GetTickCount64() + kToastMs});
}

}  // namespace vimp::host
