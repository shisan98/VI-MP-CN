#include "script_cells.h"
#include "../host/host.h"

namespace vimp::gamehost::detail {

ScriptCells::ScriptCells(std::uint64_t declared_id) { host::beginNative(declared_id); }
void ScriptCells::push(std::uint64_t cell) { host::pushCell(cell); }
const std::uint64_t* ScriptCells::finish() { return host::runNative(); }

} // namespace vimp::gamehost::detail
