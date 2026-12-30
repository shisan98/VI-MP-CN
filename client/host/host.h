// VI:MP's own base in the game: what joins the client to GTA VI. Compiled into vimp.dll; nothing is exported.
//
// It finds the game image the layer mapped, binds the natives by their own ids, and runs the client's script on the
// game's script update thread, with the keyboard, the pads, the 2D overlay and entity spawning beside it.
// The client reaches it through gamehost/ (docs/GAMEHOST.md) and through gta::invoke (invoke.h, natives.h).
// Adapted from ViceHook (MIT, see LICENSE-ViceHook and NOTICE.md).
#pragma once
#include <windows.h>
#include <cstdint>
#include "types.h"

namespace vimp::host {

// ---- Start ----------------------------------------------------------------
// Finds the game and starts everything, on a thread of its own. Call it once, from the client's DllMain; `self` is its
// module. False when this copy stays off: another one plays in this game, or an older client beside it does.
bool start(HMODULE self);

// ---- Scripts --------------------------------------------------------------
// A script's main function runs as a fiber on the game's script update
// thread. It must loop forever and call waitScript() every iteration.
void registerScript(HMODULE module, void (*main)());
void unregisterScripts(HMODULE module);
// Gives the frame back to the game; resumes after at least `ms` milliseconds
// (0 = next frame). Only valid inside a script's main fiber.
void waitScript(DWORD ms);

// ---- Natives --------------------------------------------------------------
// Natives are called by their 64-bit id (see natives.h). Only from a script
// fiber. runNative returns the result cells (up to 16), all zero when the
// native is unknown or faulted.
void beginNative(uint64_t id);
void pushCell(uint64_t cell);
uint64_t* runNative();
// TRUE when the id was found in the running game.
BOOL hasNative(uint64_t id);

// ---- Keyboard and pad -----------------------------------------------------
// Called on the script thread for each key transition while the game window
// has focus. Pad buttons (see readPads: XInput, and SDL 3 under larp) arrive
// here too, as VK_GAMEPAD_A ... VK_GAMEPAD_VIEW (winuser.h): A B X Y, the
// shoulders, the triggers, the d-pad, Menu and View.
// No keys arrive while the native console is open.
using KeyboardHandler = void (*)(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended,
                                 BOOL isWithAlt, BOOL wasDownBefore, BOOL isUpNow);
void addKeyboardHandler(KeyboardHandler handler);
void removeKeyboardHandler(KeyboardHandler handler);
// Keeps input from the game for this frame: call it every frame you need it
// (it lapses on its own). The game reads the keyboard through the layer, which
// is blocked for every key; for pads only the d-pad, A and B are blocked: Xbox
// pads read through XInput, and under larp every pad it reads through SDL 3.
constexpr uint32_t kBlockKeyboard = 1, kBlockPadNav = 2;
void blockInput(uint32_t what);
// Every pad, merged: XInput pads (Xbox pads, and anything DS4Windows or Steam
// shows as one) and, under a layer that reads controllers through SDL 3 (larp),
// the pads it sees, PlayStation pads included. Same layout as XINPUT_GAMEPAD:
// XINPUT_GAMEPAD_* button bits (A is cross, B circle), sticks -32768..32767 with
// up and right positive, triggers 0..255. Never blocked. FALSE, all zero,
// without a pad. From a script fiber.
struct PadState {
    WORD buttons;
    BYTE leftTrigger, rightTrigger;
    SHORT thumbLX, thumbLY, thumbRX, thumbRY;
};
BOOL readPads(PadState* out);

// ---- Native console -------------------------------------------------------
// Shut until the client says this server allows it (vimp_dev_tools): its key goes to the client like any other and
// vimp-natives.run waits. Shutting it closes it, drops what was queued and stops a trace. `typing`: the
// player writes somewhere else (the chat, F8, a page), so the key does not open it. Every frame, script thread.
void allowConsole(bool on, bool typing);

// ---- Overlay drawing ------------------------------------------------------
// GTA VI has no script drawing natives, so a 2D overlay is drawn on top of the
// game window. Coordinates are 0..1 of the window, origin top left.
// Draw every frame you want it shown; the list is cleared each frame.
// rgba = 0xRRGGBBAA (alpha 0 = skip, anything else is drawn).
void drawRect(float x, float y, float w, float h, uint32_t rgba);
// size: text height as a fraction of window height. align: 0 left, 1 centre, 2 right.
constexpr int kMonoText = 4;  // added to `align`: Consolas instead of Segoe UI
void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align);
// A PNG, JPEG, BMP, GIF or TIFF file; a relative path is relative to the client's
// data folder (datadir.h). Returns a texture id for drawImage, or -1 when the file isn't there.
// Load once, draw every frame.
int loadTexture(const char* utf8Path);
// h <= 0 keeps the image's aspect ratio. opacity 0..1.
void drawImage(int texture, float x, float y, float w, float h, float opacity);
// A message in the corner of the screen for a few seconds; up to five stack.
// Any thread.
void showNotification(const char* utf8);

// ---- Spawning -------------------------------------------------------------
// Creates an object, vehicle or ped and waits for it (a few frames): only from a script fiber, as it calls
// waitScript. Model keys are the game's 64-bit keys (GET_ENTITY_MODEL in the console shows one), not 32-bit
// hashes. FALSE when the game refused it or this game build is unknown; vimp-host.log says why.
BOOL spawnObject(uint64_t modelKey, Vector3 pos, Object* out);
BOOL spawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out);
BOOL spawnPed(uint64_t modelKey, Vector3 pos, float heading, Ped* out);

// ---- Misc -----------------------------------------------------------------
// The game executable's PE timestamp (1794606036 = Xbox Series 1.0.2.1).
uint32_t gameBuild();
// Address of the mapped game image.
uint8_t* gameBase();

}  // namespace vimp::host
