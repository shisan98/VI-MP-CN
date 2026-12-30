// Link the actual client adapters against the host's declarations and a
// recording implementation. No game, keyboard or display.
#include "gamehost/active_input.h"
#include "gamehost/lifecycle.h"
#include "gamehost/natives.h"
#include "gamehost/renderer.h"
#include "gamehost/spawn.h"
#include "gamehost/runtime.h"

#include <array>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace vimp::gamehost;
std::vector<std::pair<HMODULE, ScriptEntry>> registrations;
std::vector<HMODULE> removals;
std::vector<DWORD> waits;
std::vector<vimp::host::KeyboardHandler> keys, removedKeys;
std::vector<std::uint32_t> masks;
std::vector<input::KeyEvent> inputEvents;
std::vector<char> renderOrder;
std::array<float, 4> rectXYWH{};
std::array<float, 5> imageXYWHO{};
std::array<float, 3> textXYSize{};
std::uint32_t rectRGBA{}, textRGBA{};
int alignment{}, imageHandle{}, textureReturn{};
std::string textValue, texturePath;
std::vector<std::uint64_t> nativeIds, nativeArgs;
unsigned calls{};
std::uint64_t model{};
bool noResult{};
std::vector<std::uint64_t> probes;
char spawnCalled{};
unsigned spawnCount{}, buildQueries{};
std::uint32_t buildValue{};
std::uint64_t spawnKey{};
Vector3 spawnPosition{};
float spawnHeading{};
Entity initialOutput{};
BOOL record_spawn(char kind, std::uint64_t key, Vector3 pos, float heading, Entity* out) {
    ++spawnCount; spawnCalled = kind; spawnKey = key; spawnPosition = pos; spawnHeading = heading;
    initialOutput = *out;
    out->b = 0xbbbb; // The SDK can partially write on failure.
    return kind == 'o' ? 0 : -7;
}
void scriptA() {}
void scriptB() {}
void on_key(const input::KeyEvent& e) { inputEvents.push_back(e); }
}
void vimp::host::registerScript(HMODULE module, void (*entry)()) { registrations.emplace_back(module, entry); }
void vimp::host::unregisterScripts(HMODULE module) { removals.push_back(module); }
void vimp::host::waitScript(DWORD ms) { waits.push_back(ms); }
void vimp::host::addKeyboardHandler(vimp::host::KeyboardHandler handler) { keys.push_back(handler); }
void vimp::host::removeKeyboardHandler(vimp::host::KeyboardHandler handler) { removedKeys.push_back(handler); }
void vimp::host::blockInput(std::uint32_t flags) { masks.push_back(flags); }
void vimp::host::drawRect(float x, float y, float w, float h, std::uint32_t rgba) {
    renderOrder.push_back('r'); rectXYWH = {x, y, w, h}; rectRGBA = rgba;
}
void vimp::host::drawText(const char* text, float x, float y, float size, std::uint32_t rgba, int align) {
    renderOrder.push_back('t'); textValue = text; textXYSize = {x, y, size}; textRGBA = rgba; alignment = align;
}
int vimp::host::loadTexture(const char* path) {
    renderOrder.push_back('l'); texturePath = path; return textureReturn;
}
void vimp::host::drawImage(int id, float x, float y, float w, float h, float opacity) {
    renderOrder.push_back('i'); imageHandle = id; imageXYWHO = {x, y, w, h, opacity};
}
void vimp::host::beginNative(std::uint64_t id) { nativeIds.push_back(id); nativeArgs.clear(); }
void vimp::host::pushCell(std::uint64_t arg) { nativeArgs.push_back(arg); }
std::uint64_t* vimp::host::runNative() { ++calls; return noResult ? nullptr : &model; }
BOOL vimp::host::hasNative(std::uint64_t id) { probes.push_back(id); return probes.size() == 1 ? -3 : 0; }
std::uint32_t vimp::host::gameBuild() { ++buildQueries; return buildValue; }
BOOL vimp::host::spawnObject(std::uint64_t key, Vector3 pos, Object* out) { return record_spawn('o',key,pos,0.f,out); }
BOOL vimp::host::spawnPed(std::uint64_t key, Vector3 pos, float heading, Ped* out) { return record_spawn('p',key,pos,heading,out); }
BOOL vimp::host::spawnVehicle(std::uint64_t key, Vector3 pos, float heading, Vehicle* out) { return record_spawn('v',key,pos,heading,out); }

int main() {
    using namespace vimp::gamehost;
    int failed = 0;
    auto expect = [&](bool ok, const char* why) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failed; }
    };

    // Opaque owned tokens only, never dereferenced as platform handles.
    int tokenA{}, tokenB{};
    auto a = reinterpret_cast<HMODULE>(&tokenA);
    auto b = reinterpret_cast<HMODULE>(&tokenB);
    const auto& scripts = script_lifecycle();
    expect(register_script(scripts, a, scriptA) && register_script(scripts, a, scriptB)
           && register_script(scripts, b, scriptA), "register with two owners");
    expect(registrations == std::vector<std::pair<HMODULE, ScriptEntry>>{{a,scriptA},{a,scriptB},{b,scriptA}},
           "exact owners, entries, registration order");
    yield_script(0); yield_script(50);
    expect(waits == std::vector<DWORD>{0,50}, "next frame and timed wait dispatched without translation");
    expect(unregister_scripts(scripts, b) && unregister_scripts(scripts, a)
           && removals == std::vector<HMODULE>{b,a}, "one teardown request per owner");

    input::Active::subscribe<on_key>();
    if (keys.size() == 1 && keys.front()) {
        keys.front()(0xE9,0x123,0xBC,-1,0,42,0);
        keys.front()(0xE9,1,0xBC,0,1,0,1);
    }
    expect(inputEvents.size() == 2 && inputEvents[0].key == 0xE9 && inputEvents[0].repeats == 0x123
           && inputEvents[0].scan == 0xBC && inputEvents[0].extended && !inputEvents[0].alt
           && inputEvents[0].wasDown && !inputEvents[0].isUp && inputEvents[1].isUp && inputEvents[1].alt
           && !inputEvents[1].wasDown && !inputEvents[1].extended, "down/up payload and Win32 BOOL conversion");
    input::Active::unsubscribe<on_key>();
    expect(removedKeys.size() == 1 && removedKeys == keys, "unregister same SDK callback address");
    input::Active::blockForFrame(input::FrameBlock::keyboardAndPadNavigation);
    input::Active::blockForFrame(input::FrameBlock::keyboard);
    input::Active::blockForFrame(input::FrameBlock::keyboard);
    expect(masks == std::vector<std::uint32_t>{vimp::host::kBlockKeyboard | vimp::host::kBlockPadNav,vimp::host::kBlockKeyboard,vimp::host::kBlockKeyboard},
           "correct per-frame input masks including repeated request");

    GameRenderer::rect(.1f,.2f,.3f,.4f,0x12345678u);
    GameRenderer::text(u8"VI:MP á",.6f,.1f,.03f,0xABCDEF01u,2);
    textureReturn = 0;
    expect(GameRenderer::loadTexture("example.png") == 0 && texturePath == "example.png", "texture 0 is valid");
    GameRenderer::image(0,.9f,.8f,.7f,0.f,.6f);
    textureReturn = -1;
    expect(GameRenderer::loadTexture("missing.png") == -1 && texturePath == "missing.png", "preserve failed texture");
    expect(renderOrder == std::vector<char>{'r','t','l','i','l'}, "HUD submission order");
    expect(rectXYWH == std::array<float,4>{.1f,.2f,.3f,.4f} && rectRGBA == 0x12345678u, "rect geometry/RGBA");
    expect(textValue == u8"VI:MP á" && textXYSize == std::array<float,3>{.6f,.1f,.03f}
           && textRGBA == 0xABCDEF01u && alignment == 2, "text bytes, size, alignment and RGBA");
    expect(imageHandle == 0 && imageXYWHO == std::array<float,5>{.9f,.8f,.7f,0.f,.6f},
           "image geometry, aspect-ratio sentinel and opacity");

    const auto natives = game_natives();
    model = 0xF123456789ABCDEFull;
    expect(natives.entity_model({0,0}) == 0 && calls == 0 && nativeIds.empty(),
           "empty entity avoids SDK");
    expect(natives.entity_model({0x8111222233334444ull,0xfedcba9876543210ull}) == model
           && calls == 1 && nativeIds == std::vector<std::uint64_t>{0x6DEF2C9A2589560Cull}
           && nativeArgs == std::vector<std::uint64_t>{0x8111222233334444ull,0xfedcba9876543210ull},
           "model read forwards both identity cells in order and full-width result");
    noResult = true;
    expect(natives.entity_model({0,1}) == 0 && calls == 2, "null result returns sentinel");
    const NativeId probe{0xffeeddccbbaa9988ull};
    expect(has_native(probe) && !has_native(probe)
           && probes == std::vector<std::uint64_t>{probe.value,probe.value},
           "full-width existence probe, including negative result and no cache");
    for (const auto kind : {SpawnKind::object,SpawnKind::ped,SpawnKind::vehicle}) {
        const char expected = kind == SpawnKind::object ? 'o' : kind == SpawnKind::ped ? 'p' : 'v';
        const auto before = spawnCount;
        const auto r = spawn_entity({kind,model,{1.25f,-2.f,7.5f,10.f},-.5f},{0xaaaa,0xcccc});
        expect(spawnCount == before + 1 && spawnCalled == expected && spawnKey == model,
               "one spawn dispatch of the requested kind and full model key");
        expect(spawnPosition.x == 1.25f && spawnPosition.y == -2.f && spawnPosition.z == 7.5f
               && spawnPosition._w == 10.f && spawnHeading == (expected == 'o' ? 0.f : -.5f),
               "all position lanes and heading preserved");
        expect(initialOutput.a == 0xaaaa && initialOutput.b == 0xcccc && r.entity.first == 0xaaaa
               && r.entity.second == 0xbbbb && r.status == (expected == 'o' ? 0 : -7),
               "initial and partially written outputs preserved independently of raw status");
    }
    buildValue = 0xffffffffu;
    const auto& runtime = runtime_info();
    expect(runtime.game_build_stamp() == buildValue && buildQueries == 1,
           "actual build provider");
    buildValue = 0;
    expect(runtime.game_build_stamp() == 0 && buildQueries == 2, "unknown game stamp is not cached or replaced");
    if (!failed) std::puts("host adapter dispatch: all checks passed");
    return failed ? 1 : 0;
}
