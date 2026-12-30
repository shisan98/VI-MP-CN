// dui_test: DUIs (CreateDui) through the real page helper, no game: each page's picture as it goes into the game's
// textures (page_texture_test copies those on a Direct3D 12 device).
//   dui_test <vimp.exe>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>

#include "dui_surface.h"
#include "nui.h"
#include "page_texture.h"

namespace {
int g_bad = 0;
std::string g_called;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    if (!ok) ++g_bad;
}

const char kPage[] = R"html(<!DOCTYPE html><html><head><style>
html,body{margin:0;height:100%;background:#204060}#b{position:absolute;left:100px;top:50px;width:40px;height:40px}
</style></head><body><div id="b"></div><script>
const paint=c=>{document.body.style.background=c};
b.onclick=()=>paint('#a01050');
addEventListener('wheel',e=>paint(e.deltaY<0?'#0090c0':'#ff0000'));
addEventListener('message',e=>{const d=e.data;
 if(d.color)paint(d.color);
 if(d.size)paint(Math.abs(innerWidth-d.size[0])<5&&Math.abs(innerHeight-d.size[1])<5?'#105020':'#ff0000');
 if(d.ask)fetch('https://'+GetParentResourceName()+'/hello',{method:'POST',body:JSON.stringify({n:7})})
  .then(r=>r.json()).then(j=>paint(j.color))});
</script></body></html>)html";
// A site of its own: the top page, with nothing of ours in it. What it posts to vimp.exe must go nowhere.
const char kSite[] =
    "data:text/html,<body style='margin:0;background:rgb(16,32,48)'><script>"
    "try{window.ipc.postMessage(JSON.stringify({t:'call',id:1,res:'tv',name:'stolen',body:'{}'}))}catch(e){}"
    "addEventListener('message',e=>{document.body.style.background=e.data.color})</script>";

const std::map<std::string, std::string> kFiles = {{"html/index.html", kPage}, {"client.lua", "secret()"}};
const std::map<std::string, std::string>* filesOf(const std::string& asked, std::string& name) {
    if (asked != "tv") return nullptr;
    name = "TV";
    return &kFiles;
}

void turn() {
    nui::poll([](const std::string& res, const std::string& name, const std::string& body, uint32_t id, const std::string&) {
        g_called += res + "/" + name + body + ";";
        nui::reply(id, R"({"color":"#7030b0"})");
    });
    nui::flush();
    for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
    Sleep(5);
}
bool until(const std::function<bool()>& done, unsigned ms = 30000) {
    for (const uint64_t end = GetTickCount64() + ms; GetTickCount64() < end; turn())
        if (done()) return true;
    return false;
}
// The first DUI's slot, and so on, has this colour at (x, y) of its texture.
bool shows(int dui, uint32_t rgb, uint32_t x = 5, uint32_t y = 5) {
    uint32_t have = 0;
    const bool ok = until([&] {
        have = pagetex::pixelForTest(pagetex::kSlots + dui, x, y);
        if (!have) return false;
        for (int c = 0; c < 24; c += 8)
            if (std::abs(static_cast<int>((have >> c) & 255) - static_cast<int>((rgb >> c) & 255)) > 3) return false;
        return true;
    });
    if (!ok) std::printf("  it has %08X, not %06X: %s\n", have, rgb, pagetex::info().c_str());
    return ok;
}

void sizes() {
    bool apart = true;
    for (int a = 0; a < duisurf::kSizes; ++a) {
        const auto s = duisurf::textureSize(1281, 720, a);
        apart = apart && s.w % 2 == 0 && s.h % 2 == 0 && s.w < 1280 && s.h < 720;
        for (int b = 0; b < a; ++b) {
            const auto o = duisurf::textureSize(1281, 720, b);
            apart = apart && (s.w != o.w || s.h != o.h);
        }
    }
    expect(apart, "every size to try is another one, even and never the DUI's");
    expect(!duisurf::textureSize(16, 16, 0).w && !duisurf::textureSize(400, 400, duisurf::kSizes).w, "none for one too small, or after the last");
    expect(nui::duiResource("nui://TV/html/index.html") == "tv" && nui::duiResource("https://cfx-nui-tv") == "tv" &&
               nui::duiResource("https://example.org/nui://tv/").empty(),
           "the resource of an address");
}
}  // namespace

int main(int argc, char** argv) {
    sizes();
    if (argc < 2) return std::printf("usage: dui_test <vimp.exe>\n"), 2;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 1;
    // The game's window, which the page helper follows.
    HWND window = CreateWindowExW(0, L"STATIC", L"DUI test", WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    nui::init(argv[1], [](const char* line) { std::puts(line); }, true);
    std::string why;
    expect(!nui::duiCreate("tv", "nui://tv/html/index.html", 8, 300, filesOf, why), "one too small is refused");

    const uint32_t tv = nui::duiCreate("TV", "nui://tv/html/index.html", 400, 300, filesOf, why);
    expect(tv != 0 && !nui::duiAvailable(tv), "a DUI, not available at once");
    const bool drawn = until([&] { return nui::duiAvailable(tv); }, 60000);
    expect(drawn, "available once its page draws");
    if (!drawn) return nui::shutdown(), 1;  // nothing below can pass
    uint32_t w = 0, h = 0;
    const bool set = nui::duiTexture(tv, w, h, 30, why);
    if (!set) std::printf("  %s\n", why.c_str());
    expect(set && w == 398 && h == 298, "a texture size of its own");
    expect(shows(0, 0x204060), "a resource's page without a ui_page");
    nui::duiMessage(tv, R"({"size":[400,300]})");
    expect(shows(0, 0x105020), "SendDuiMessage, and the page has the size asked for");
    nui::duiMessage(tv, R"({"ask":1})");
    expect(shows(0, 0x7030b0) && g_called == R"(TV/hello{"n":7};)" , "a callback goes to its resource and the answer comes back");
    nui::duiMouse(tv, "move", "120", "70");
    nui::duiMouse(tv, "down", "left", "0");
    nui::duiMouse(tv, "up", "left", "0");
    expect(shows(0, 0xa01050), "a click where the script put the mouse");
    nui::duiMouse(tv, "wheel", "120", "0");
    expect(shows(0, 0x0090c0), "the wheel, a positive step up");

    // Taller than the monitors, beside the first.
    const uint32_t tall = nui::duiCreate("TV", "https://cfx-nui-tv/html/index.html", 500, 3000, filesOf, why);
    w = h = 0;
    expect(tall && nui::duiTexture(tall, w, h, 30, why), "a second one");
    nui::duiMessage(tall, R"({"size":[500,3000]})");  // before its page has loaded: it waits
    expect(shows(1, 0x105020, 5, 2900), "larger than the monitors: the page still has its size");
    expect(shows(0, 0x0090c0), "and the first keeps its own");
    uint32_t sw = 398, sh = 298;
    expect(!nui::duiTexture(tall, sw, sh, 30, why), "a texture size another has is refused");

    g_called.clear();
    nui::duiUrl(tv, kSite, filesOf);
    expect(shows(0, 0x102030), "SetDuiUrl to another address");
    nui::duiMessage(tv, R"({"color":"#c08040"})");
    expect(shows(0, 0xc08040), "a message to it");
    expect(g_called.empty(), "it cannot call a resource through our bridge");
    nui::duiUrl(tv, "nui://tv/html/index.html", filesOf);
    nui::duiMessage(tv, R"({"color":"#308070"})");
    expect(shows(0, 0x308070), "and back to the resource's page");
    nui::duiUrl(tv, "file:///C:/Windows/win.ini", filesOf);
    until([] { return false; }, 1000);
    expect(shows(0, 0x308070), "an address that is not allowed changes nothing");

    nui::duiDestroy(tall);
    expect(!nui::duiAvailable(tall), "destroyed");
    nui::drop("TV");
    expect(!nui::duiAvailable(tv), "it goes with its resource");
    uint32_t last = 0;
    for (int i = 0; i < pagetex::kDuiSlots; ++i) last = nui::duiCreate("tv", "about:blank", 64, 64, filesOf, why);
    expect(last && !nui::duiCreate("tv", "about:blank", 64, 64, filesOf, why), "eight at once, not nine");
    expect(until([&] { return nui::duiAvailable(last); }, 60000), "and the eighth draws");
    nui::reset();
    nui::shutdown();
    std::printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    return g_bad ? 1 : 0;
}
