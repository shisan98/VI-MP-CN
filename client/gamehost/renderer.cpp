// Only the production HUD backend imports the SDK's overlay drawing functions.
// Resource NUI composition and its platform-specific capability checks are separate.
#include "renderer.h"
#include "../host/host.h"

namespace vimp::gamehost {
static_assert(GameRenderer::kMono == host::kMonoText);
void GameRenderer::rect(float x, float y, float w, float h, std::uint32_t rgba) {
    host::drawRect(x, y, w, h, rgba);
}
void GameRenderer::text(const char* utf8, float x, float y, float size, std::uint32_t rgba, int align) {
    host::drawText(utf8, x, y, size, rgba, align);
}
int GameRenderer::loadTexture(const char* utf8Path) {
    return host::loadTexture(utf8Path);
}
void GameRenderer::image(int texture, float x, float y, float w, float h, float opacity) {
    host::drawImage(texture, x, y, w, h, opacity);
}
}  // namespace vimp::gamehost
