#include "camera.h"
#include "../host/natives.h"

namespace vimp::gamehost {

bool GameCamera::is_screen_faded_in() {
    return CAM::IS_SCREEN_FADED_IN() != FALSE;
}

void GameCamera::render_script_cameras_now(bool enabled) {
    CAM::RENDER_SCRIPT_CAMS(enabled ? TRUE : FALSE, FALSE, 0, TRUE, FALSE, 0);
}

} // namespace vimp::gamehost
