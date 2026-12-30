#include "lifecycle.h"
#include "../host/host.h"

namespace vimp::gamehost {
namespace {

void add_script(void* module, ScriptEntry entry) {
    host::registerScript(static_cast<HMODULE>(module), entry);
}

void remove_scripts(void* module) {
    host::unregisterScripts(static_cast<HMODULE>(module));
}

// Constant initialization is important here: the client uses this table in
// DllMain and may unregister during process teardown.
constexpr ScriptLifecycle kScripts{&add_script, &remove_scripts};

}  // namespace

const ScriptLifecycle& script_lifecycle() noexcept {
    return kScripts;
}

void yield_script(std::uint32_t milliseconds) noexcept {
    host::waitScript(milliseconds);
}

}  // namespace vimp::gamehost
