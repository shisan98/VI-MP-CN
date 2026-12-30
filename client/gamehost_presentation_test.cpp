#include "gamehost/presentation.h"
#include <cstdio>
using namespace vimp::gamehost;
static_assert(page_helper_state(false, false, false) == PageHelper::Idle);
static_assert(page_helper_state(false, true, false) == PageHelper::Starting);
static_assert(page_helper_state(false, true, true) == PageHelper::Connected);
static_assert(page_helper_state(true, true, true) == PageHelper::Failed);

int main() {
    struct Case { PresentationStatus state; const char* expected; };
    const Case cases[] = {
        {{}, "NUI: helper=idle registered(resource/personal)=0/0 surface=not-requested in-frame-submissions(session)=0; visibility not measured"},
        {{PageHelper::Starting, 1, 0, true, false, 0}, "NUI: helper=starting registered(resource/personal)=1/0 surface=requested/not-announced in-frame-submissions(session)=0; visibility not measured"},
        {{PageHelper::Connected, 2, 1, true, true, 0}, "NUI: helper=connected registered(resource/personal)=2/1 surface=announced in-frame-submissions(session)=0; visibility not measured"},
        {{PageHelper::Connected, 1, 0, false, false, 0}, "NUI: helper=connected registered(resource/personal)=1/0 surface=not-requested in-frame-submissions(session)=0; visibility not measured"},
        {{PageHelper::Failed, 0, 0, false, false, 19}, "NUI: helper=failed registered(resource/personal)=0/0 surface=not-requested in-frame-submissions(session)=19; visibility not measured"},
    };
    for (const auto& c : cases) {
        const auto actual = describe(c.state);
        if (actual != c.expected) { std::fprintf(stderr, "unexpected diagnostic: %s\n", actual.c_str()); return 1; }
    }
}
