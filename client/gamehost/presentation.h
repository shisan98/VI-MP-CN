// Read-only observations. The page helper can present in its own window (e.g.
// WKWebView), so a shared surface or an in-frame draw is not required for NUI.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace vimp::gamehost {

enum class PageHelper { Idle, Starting, Connected, Failed };

constexpr PageHelper page_helper_state(bool failed, bool started, bool connected) noexcept {
    if (failed) return PageHelper::Failed;
    if (connected) return PageHelper::Connected;
    return started ? PageHelper::Starting : PageHelper::Idle;
}

struct PresentationStatus {
    PageHelper helper{PageHelper::Idle};
    std::size_t resource_pages{}, personal_pages{}; // registered in client, not browser readiness
    bool surface_requested{}, surface_announced{};
    std::uint32_t frame_submissions{}; // lifetime of this client module (not per page)
};

inline std::string describe(const PresentationStatus& s) {
    const char* helper = "idle";
    switch (s.helper) {
    case PageHelper::Idle: break;
    case PageHelper::Starting: helper = "starting"; break;
    case PageHelper::Connected: helper = "connected"; break;
    case PageHelper::Failed: helper = "failed"; break;
    }
    // An announcement may be used for input routing even when another window
    // paints the page. Do not call it proof that a compositor is presenting.
    const char* surface = s.surface_announced ? "announced" :
                          s.surface_requested ? "requested/not-announced" : "not-requested";
    return std::string("NUI: helper=") + helper + " registered(resource/personal)="
        + std::to_string(s.resource_pages) + "/" + std::to_string(s.personal_pages)
        + " surface=" + surface + " in-frame-submissions(session)="
        + std::to_string(s.frame_submissions) + "; visibility not measured";
}

} // namespace vimp::gamehost
