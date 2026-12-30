#include "gamehost/host.h"
#include "gamehost/input.h"
#include "gamehost/natives.h"

#include <cstdio>
#include <initializer_list>

namespace {
using namespace vimp::gamehost;

struct Recorder {
    int registrations = 0;
    int removals = 0;
    ScriptEntry last_entry = nullptr;
};

void sample_script() {}

void add(void* module, ScriptEntry entry) {
    auto& recorder = *static_cast<Recorder*>(module);
    ++recorder.registrations;
    recorder.last_entry = entry;
}
void remove_all(void* module) {
    ++static_cast<Recorder*>(module)->removals;
}

using namespace vimp::gamehost::input;
struct FakeInput {
    static inline KeyHandler subscribed{};
    static inline int blocks{};
    static inline FrameBlock last{};
    template<KeyHandler Handler> static void subscribe() { subscribed = Handler; }
    template<KeyHandler Handler> static void unsubscribe() { if (subscribed == Handler) subscribed = nullptr; }
    static void blockForFrame(FrameBlock block) { ++blocks; last = block; }
};
KeyEvent received{};
void on_key(const KeyEvent& event) { received = event; }
int model_reads{};
EntityRef read_ref{};
std::uint64_t read_model(EntityRef ref) { ++model_reads; read_ref = ref; return 0xF123456789ABCDEFull; }
} // namespace

int main() {
    using namespace vimp::gamehost;
    int failures = 0;
    const auto check = [&](bool ok, const char* description) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", description);
            ++failures;
        }
    };
    const HostInfo current{kApiMajor, kApiMinor, capability_bit(Capability::script_lifecycle), "test"};
    check(compatible(current), "current API accepted");
    check(!compatible(current, kApiMajor + 1, 0), "different major rejected");
    check(!compatible(current, kApiMajor, kApiMinor + 1), "newer required minor rejected");
    const HostInfo future{kApiMajor, kApiMinor + 1, current.capabilities, "test"};
    check(compatible(future, kApiMajor, kApiMinor), "new minor accepts old requirements");
    const HostInfo v1_0{kApiMajor, 0, current.capabilities, "test"};
    check(compatible(v1_0, kApiMajor, 0) && !compatible(v1_0), "v1.0 satisfies its own requirements, not the current minor");
    check(supports(current, Capability::script_lifecycle), "advertised capability available");
    const HostInfo empty{kApiMajor, kApiMinor, 0, "test"};
    check(!supports(empty, Capability::script_lifecycle), "absent capability unavailable");

    const HostInfo incompatible{kApiMajor + 1, kApiMinor, current.capabilities, "test"};
    check(!supports(incompatible, Capability::script_lifecycle), "capability does not override incompatible major");
    check(!supports(current, static_cast<Capability>(0)), "zero is not a capability");
    check(!supports(current, static_cast<Capability>(current.capabilities | capability_bit(Capability::entity_model))),
          "one operation cannot stand in for a capability group");
    check(!supports(current, Capability::entity_model), "known but missing capability rejected");
    Recorder recorder;
    const ScriptLifecycle valid{add, remove_all};
    // Reject incomplete tables as a unit: never register a script we cannot unregister.
    for (const ScriptLifecycle api : {ScriptLifecycle{}, ScriptLifecycle{add, nullptr},
                                      ScriptLifecycle{nullptr, remove_all}}) {
        check(!register_script(api, &recorder, sample_script), "incomplete table cannot register");
        check(!unregister_scripts(api, &recorder), "incomplete table cannot unregister");
    }
    check(!register_script(valid, nullptr, sample_script), "null owner cannot register");
    check(!register_script(valid, &recorder, nullptr), "null entry cannot register");
    check(!unregister_scripts(valid, nullptr), "null owner cannot unregister");
    check(recorder.registrations == 0 && recorder.removals == 0, "rejected calls have no effects");
    check(register_script(valid, &recorder, sample_script), "dispatch registration");
    check(recorder.registrations == 1 && recorder.last_entry == sample_script, "exact entry delivered once");
    check(unregister_scripts(valid, &recorder), "dispatch unregister");
    check(recorder.removals == 1, "exact owner unregistered once");
    const auto& linked = host_info();
    check(compatible(linked), "compiled backend matches the contract");
    check(linked.backend_name && *linked.backend_name, "backend name is provided");
    for (const auto capability : {Capability::script_lifecycle, Capability::keyboard_events,
                                  Capability::input_blocking, Capability::overlay_drawing,
                                  Capability::entity_model, Capability::runtime_info, Capability::gamepad_query,
                                  Capability::entity_spawning, Capability::native_availability,
                                  Capability::entity_observation, Capability::vehicle_services,
                                  Capability::ped_observation, Capability::camera_presentation}) {
        check(supports(linked, capability), "linked the host service is disclosed");
    }
    using Input = GameInput<FakeInput>;
    Input::subscribe<on_key>();
    check(FakeInput::subscribed == on_key, "key handler registered unchanged");
    if (FakeInput::subscribed) FakeInput::subscribed({65, 2, 30, true, false, true, false});
    check(received.key == 65 && received.repeats == 2 && received.scan == 30 && received.extended &&
          !received.alt && received.wasDown && !received.isUp, "key event payload preserved");
    Input::blockForFrame(FrameBlock::keyboard);
    Input::blockForFrame(FrameBlock::keyboardAndPadNavigation);
    check(FakeInput::blocks == 2 && FakeInput::last == FrameBlock::keyboardAndPadNavigation,
          "frame blocking is forwarded without caching");
    Input::unsubscribe<on_key>();
    check(!FakeInput::subscribed, "same callback identity removed");
    const GameNatives no_native{};
    const GameNatives model{read_model};
    check(no_native.entity_model({1, 2}) == 0, "unavailable native read returns sentinel");
    check(model.entity_model({0, 0}) == 0 && model_reads == 0, "empty entity does not call backend");
    check(model.entity_model({0, 0x1234}) == 0xF123456789ABCDEFull && model_reads == 1 &&
          read_ref.first == 0 && read_ref.second == 0x1234, "64-bit model key and both entity cells preserved");
    check(model.entity_model({42, 0}) == 0xF123456789ABCDEFull && model_reads == 2 &&
          read_ref.first == 42 && read_ref.second == 0, "either nonzero cell identifies an entity");
    if (!failures) std::puts("GameHost contract: all checks passed");
    return failures == 0 ? 0 : 1;
}
