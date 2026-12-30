// Camera presentation controls. Call on the game script thread, at the original
// transition or tick. Do not infer browser or NUI readiness from a game fade.
#pragma once

namespace vimp::gamehost {
struct GameCamera {
    [[nodiscard]] static bool is_screen_faded_in();
    // Switch the game's script-camera renderer immediately. This does not create,
    // activate, or destroy a camera. There is no implicit per-frame reassertion.
    static void render_script_cameras_now(bool enabled);
};
} // namespace vimp::gamehost
