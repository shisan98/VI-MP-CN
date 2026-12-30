// NUI: resource web pages (FiveM's `ui_page`) over the game. The browser is not in the game: vimp.exe
// (`vimp nui`, cli/src/nui.rs) shows the pages in a transparent WebView2 window kept over the game's
// window, and talks to vimp.dll over a local TCP socket. scripts.cpp drives this; everything here runs
// on the game's script thread, never blocks, and does nothing until a resource with a page starts.
//
// Frames on the socket (both ways): u32 length, then the body: u8 kind, then its fields, each a u32
// length and its bytes (numbers as 4 bytes, little-endian).
#pragma once
#include "gamehost/presentation.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "nui_media.h"

namespace nui {

class ResourceStartup {
public:
    explicit ResourceStartup(const std::string& res);
    ~ResourceStartup();
    ResourceStartup(const ResourceStartup&) = delete;
    ResourceStartup& operator=(const ResourceStartup&) = delete;

private:
    friend void rawRoute(const std::string&, const std::string&, bool);
    std::string res_, routes_;
    std::size_t offset_;
    ResourceStartup* previous_;
};

// The vimp.exe that shows the pages (empty: resource pages stay off) and the log. `ingame` (vimp.dll always
// asks for it): the pages are drawn in the game's window and get the game's input there (nui_surface.h), the
// game keeps the foreground. Until the helper says it can (FROM_SURFACE), and with an older vimp.exe, the window
// mode goes on as before.
// `cursorMode`: nui_surface.h, setCursorMode (0 auto). `inFrame` (vimp.dll always asks for it):
// in-game pages are drawn into the game's own frame (nui_frame.h), else (overlay) in a layered window over it.
void init(const std::string& hostExe, void (*log)(const char*), bool ingame = false, int cursorMode = 0, bool inFrame = true,
          bool (*devtoolsOff)() = nullptr);
// The pages are drawn in the game (in-game mode, and the helper does it).
bool ingame();
// Local diagnostic sampled on the script thread; never starts or contacts the helper.
::vimp::gamehost::PresentationStatus presentationStatus();
// In-game mode: a page holds the keyboard without SetNuiFocusKeepInput: the game must not act on keys
// (scripts.cpp blocks them every frame; key mappings and voice PTT wait), as when the page window was in front.
bool keyboardTaken();
// A page holds the cursor without SetNuiFocusKeepInput (either mode): the game must not read the mouse, so its camera
// does not turn and its clicks do not land under the page (mouseblock.h).
bool cursorTaken();
// A resource with a page started: its files go over and the page opens (the helper starts the first time).
void page(const std::string& res, const std::string& path, const std::map<std::string, std::string>& files);
// It stopped: its page goes, and with it the focus it held.
void drop(const std::string& res);
void rawRoute(const std::string& res, const std::string& name, bool enabled);
#ifdef VIMP_NUI_TEST
std::string pendingFramesForTest();
#endif
bool hasPage(const std::string& res);
// SendNUIMessage: a JSON text, to the resource's page as a `message` event.
void message(const std::string& res, const std::string& json);
// SetNuiZindex: draw this resource's page at the requested layer.
void zIndex(const std::string& res, int32_t value);
// What the page window tells the server once this process is gone (cli/src/goodbye.rs): `datagram` to `server` (numeric, with
// its port) from our port. Empty: nothing, we are in no server.
void goodbye(const std::string& server, uint16_t port, const std::string& datagram);
// SetNuiFocus: keyboard and mouse to the page (the game gets neither unless keepInput is set).
void focus(const std::string& res, bool keyboard, bool cursor);
// SetNuiFocusKeepInput: keeps game keyboard input active when cursor-only focus is held (and allows key mappings /
// voice PTT while keyboard focus is held).
void keepInput(const std::string& res, bool keep);
bool focused();
bool keepingInput();
void onConsole(void (*said)(const std::string& res, int level, const std::string& text));
// True when the foreground window belongs to the NUI helper process (`vimp.exe nui`).
bool helperFocused();
// GetNuiCursorPosition: cursor position in pixels relative to the game's client area.
bool cursorPosition(int& x, int& y);
// SetCursorLocation: normalized [0..1] coordinates inside the game's client area (only while game/NUI is in front).
bool setCursorLocation(float x, float y);
// The answer to a page's call (the callback's cb), by the call's id.
void reply(uint32_t id, const std::string& text, const std::string& metadata = std::string());
// Every frame: connects, sends and reads. `call` gets each callback the pages made: resource, name,
// body (as the page sent it) and the id to reply to.
void poll(const std::function<void(const std::string&, const std::string&, const std::string&, uint32_t, const std::string&)>& call);
struct PageError {
    std::string res, text, line;
};
std::vector<PageError> takeErrors();
// Sends what was queued since the last poll() at the end of the scripts' frame: without it a message waited for the
// next frame of the game before it left.
void flush();

// The server dropped us: every page goes (the helper stays for the next server), but `keep`'s: the server's loading
// screen stays over the join (loadscreen.h) until it is closed.
void reset(const std::string& keep = std::string());

// The player's own pages (personal.h): shown in a sandbox apart from the resources' pages (cli/src/nui.rs). They
// call nothing back, never take the focus, and get only `personalMessage` (the fixed feed). reset() leaves them.
void personalPage(const std::string& name, const std::string& path, const std::map<std::string, std::string>& files);
void personalDrop(const std::string& name);
void personalMessage(const std::string& name, const std::string& json);
bool hasPersonal();
// False once the page window could not start or went away: personal pages stay off this session.
bool usable();
// ---- DUI (CreateDui): pages with a browser of their own, for the game's textures (dui_surface.h) ----
// `files`: a resource's files by its name in any case, and `name` its real one; null when it is not here.
using FilesOf = std::function<const std::map<std::string, std::string>*(const std::string& asked, std::string& name)>;
// A DUI of `res` (it goes when `res` stops). 0 and `why`: refused.
uint32_t duiCreate(const std::string& res, const std::string& url, int w, int h, const FilesOf& files, std::string& why);
void duiDestroy(uint32_t id);
// Its page draws: the first picture is here.
bool duiAvailable(uint32_t id);
bool duiUrl(uint32_t id, const std::string& url, const FilesOf& files);
bool duiMessage(uint32_t id, const std::string& json);
// kind: "move" (x, y), "down" / "up" (a button's name), "wheel" (deltaY, deltaX).
bool duiMouse(uint32_t id, const char* kind, const std::string& a, const std::string& b);
// Shows it in every texture of the game of tw x th pixels, at most `perSecond` pictures a second. Both 0: a size of its
// own is chosen (the one it has, when it has one) and given back.
bool duiTexture(uint32_t id, uint32_t& tw, uint32_t& th, uint32_t perSecond, std::string& why);
void duiClearTexture(uint32_t id);
// The resource whose page `url` is ("" when it is another address).
std::string duiResource(const std::string& url);

// The microphone and the webcam (nui_media.h): `file` keeps the player's answers, `server` is the one played on.
void mediaInit(const std::string& file, const std::string& server);
nui_media::Permissions& media();
// While the player answers a page in the F2 menu, the page that holds the keyboard does not get it.
void suspendKeyboard(bool on);
// Opens WebView2 DevTools for active resource pages (`nui_devtools` in F8). False if no page window is running.
bool openDevTools();
// Toggles a bounded native NUI timing trace. No effect when server diagnostics are disabled.
bool toggleProfile();
// vimp.dll is unloaded while the game goes on (`reload` in the host's console): the page window goes with it.
// Without this the old window stayed over the game beside the new one's (12-13: two speedometers, the old one
// shown on foot). Takes no lock and allocates nothing: it runs in DllMain.
void shutdown();

}  // namespace nui
