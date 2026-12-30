#!/usr/bin/env python3
"""Keep the host's services (client/host/host.h) behind VI:MP's game-host adapters.

First-party production client sources only; the host itself (client/host), third-party headers, preview and
test stubs are not checked. This is a dependency regression check,
not a C++ compiler, runtime parity proof, or count of GTA natives. The known
surface is client/host/host.h: when it gains a function, add it here. No dependency or network required.
"""
import argparse
import json
from collections import Counter, deque
from pathlib import Path
import re
import sys

# Map each service to the adapters that own it; empty means not used by the
# client.
ADAPTERS = {
    "gamehost/lifecycle.cpp": "registerScript unregisterScripts waitScript",
    "gamehost/host_input.h": "addKeyboardHandler removeKeyboardHandler blockInput readPads",
    "gamehost/renderer.cpp": "drawRect drawText loadTexture drawImage",
    "gamehost/natives.cpp": "beginNative pushCell runNative hasNative",
    "gamehost/spawn.cpp": "spawnPed spawnObject spawnVehicle",
    "gamehost/runtime.cpp": "gameBuild",
}
ADAPTERS["gamehost/script_cells.cpp"] = "beginNative pushCell runNative"
OWNERS = {s: {p for p, group in ADAPTERS.items() if s in group.split()}
          for services in ADAPTERS.values() for s in services.split()}
OWNERS.update(dict.fromkeys(("hostLog", "showNotification", "gameBase"), ()))
# Existing checked engine-native calls and low-level client code are not new
# public GameHost services. Budgets allow removal, but not new files or growth.
LEGACY = {
    "actionprobe.h": {"gta::invoke": 4},
    "aimsync.h": {"gta::invoke": 7},
    "animsync.h": {"gta::invoke": 27, "gameBase": 4},
    "blips.h": {"gta::invoke": 2},
    "boom.h": {"gta::invoke": 4},
    "carry.h": {"gta::invoke": 10},
    "clearworld.h": {"gta::invoke": 6, "gameBase": 2},
    "combatsync.h": {"gta::invoke": 13, "gameBase": 1},
    "crimesync.h": {"gta::invoke": 4},
    "dentrestore.h": {"gta::invoke": 2, "gameBase": 2},
    "dentsample.h": {"gameBase": 1},
    "drivetrainread.h": {"gameBase": 1},
    "drops.h": {"gta::invoke": 3},
    "emotesync.h": {"gta::invoke": 1},
    "freeroam.h": {"gta::invoke": 2, "gameBase": 4},
    "gamehost/vehicle.cpp": {"gta::invoke": 2},  # petrol, by number: natives.h has no names for it
    "gameeventsync.h": {"gta::invoke": 4},
    "gamescripts.h": {"gta::invoke": 5},
    "gearsync.h": {"gta::invoke": 17},
    "grimesync.h": {"gta::invoke": 12},
    "indoorsync.h": {"gta::invoke": 6},
    "localplate.h": {"gameBase": 1},
    "lookat.h": {"gta::invoke": 2},
    "mapreveal.h": {"gta::invoke": 2, "gameBase": 1},
    "movedsync.h": {"gta::invoke": 3},
    "npcsync.h": {"gta::invoke": 10},
    "objsync.h": {"gta::invoke": 3},
    "outfit_metaped.h": {"gta::invoke": 3, "gameBase": 1},
    "outfitsync.h": {"gta::invoke": 12, "gameBase": 1},
    "passenger.h": {"gta::invoke": 27},
    "pausekeep.h": {"gta::invoke": 2, "gameBase": 1},
    "pausemenu_rows.h": {"gta::invoke": 1, "gameBase": 1},
    "paxtest.h": {"gta::invoke": 4},
    "pedactivity.h": {"gta::invoke": 10},
    "pedbody.h": {"gameBase": 1},
    "pendingguard.h": {"gameBase": 1},
    "playerbones.h": {"gameBase": 1},
    "polishsync.h": {"gta::invoke": 18},
    "population.h": {"gta::invoke": 10},
    "propsync.h": {"gta::invoke": 7},
    "ridesync.h": {"gta::invoke": 6},
    "signtext.h": {"gta::invoke": 3, "gameBase": 1},
    "slowmo.h": {"gameBase": 2},
    "speechlog.h": {"gta::invoke": 3},
    "towsync.h": {"gta::invoke": 11},
    "trainsync.h": {"gta::invoke": 6},
    "trafficsync.h": {"gta::invoke": 3},
    "tuningsync.h": {"gameBase": 1},
    "vehicle_shop.h": {"gta::invoke": 2, "gameBase": 1},
    "vehsync.h": {"gta::invoke": 69, "gameBase": 1},
    "vimp.cpp": {"gta::invoke": 88, "gameBase": 12},
    "weaponsync.h": {"gta::invoke": 3, "gameBase": 1},
    "worldsync.h": {"gta::invoke": 8},
}

# C++ lexical tokens: comments and quoted/embedded script code are ignored.
LEX = re.compile(
    r'(?P<skip>\s+|//(?:\\\r?\n|[^\r\n])*|/\*[\s\S]*?\*/)'
    r'|(?P<raw>(?:u8|u|U|L)?R"(?P<delim>[^ ()\\\s]{0,16})\([\s\S]*?\)(?P=delim)")'
    r'|(?P<string>(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*")'
    r"|(?P<char>(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*')"
    r'|(?P<token>[A-Za-z_]\w*|::|->|.)'
)


def references(source):
    """Yield (service, line) references: host::name, gta::invoke, and an alias or `using` of the whole host namespace."""
    line, previous, prior = 1, "", ""
    for m in LEX.finditer(source):
        val = m.group()
        where = line
        line += val.count("\n")
        if m.lastgroup == "skip":
            continue
        if previous == "::" and prior == "host" and val in OWNERS:
            yield val, where
        elif previous == "::" and prior == "gta" and val == "invoke":
            yield "gta::invoke", where
        elif val == ";" and previous == "host" and prior == "::":
            yield "namespace host", where
        prior, previous = previous, val


# Operations whose direct callers have all been migrated. Other operations in
# the same domain remain visible in the inventory but are NOT forbidden.
MIGRATED = {
    "gamehost/vehicle.cpp": {
        "VEHICLE::GET_VEHICLE_ENGINE_HEALTH", "VEHICLE::GET_VEHICLE_BODY_HEALTH",
        "VEHICLE::SET_VEHICLE_DOORS_LOCKED", "VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
        "VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
        "VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
    },
    "gamehost/ped.cpp": {"PED::" + op for op in (
        "IS_PED_RAGDOLL", "IS_PED_JUMPING", "IS_PED_FALLING", "IS_PED_CLIMBING",
        "IS_PED_VAULTING", "_IS_PED_CLIMBING_LADDER", "IS_PED_SWIMMING", "IS_PED_SWIMMING_UNDER_WATER",
        "IS_PED_DUCKING", "IS_PED_SHOOTING", "IS_PED_IN_MELEE_COMBAT", "GET_PED_IS_BEING_GRAPPLED",
        "IS_PED_GETTING_INTO_A_VEHICLE", "IS_PED_IN_VEHICLE",
    )},
    "gamehost/camera.cpp": {"CAM::IS_SCREEN_FADED_IN", "CAM::RENDER_SCRIPT_CAMS"},
}
DOMAIN_OWNER = {name: rel for rel, names in MIGRATED.items() for name in names}


# A partial domain is enforced only in the callers that have migrated. Other
# consumers remain visible without a giant line- or symbol-count allowlist.
ENTITY_READS = {"ENTITY::" + op for op in
                ("DOES_ENTITY_EXIST", "GET_ENTITY_COORDS", "GET_ENTITY_HEADING", "GET_ENTITY_SPEED")}
PARTIAL = {
    "gamehost/ped.cpp": ({
        "PED::IS_PED_IN_ANY_VEHICLE", "PLAYER::PLAYER_PED_ID", "PLAYER::GET_PLAYER_INDEX",
    }, {"vimp.cpp", "ui.h"}),
    "gamehost/entities.cpp": (ENTITY_READS, {
        "actionprobe.h", "blips.h", "boom.h", "lookat.h", "phone.h", "ui.h", "vimp.cpp",
    }),
}


def qualified_calls(source, domains):
    """Explicit DOMAIN::operation(...) syntax only; not AST or runtime coverage."""
    line = 1
    tail = deque(maxlen=3)
    for token in LEX.finditer(source):
        value = token.group()
        where = line
        line += value.count("\n")
        if token.lastgroup == "skip":
            continue
        if value == "(" and len(tail) == 3:
            (domain, start), (qualifier, _), (operation, _) = tail
            if domain in domains and qualifier == "::" and operation.isidentifier():
                yield f"{domain}::{operation}", start
        tail.append((value, where))


def findings(rel, source, domains):
    seen = Counter()
    for name, where in references(source):
        if rel in OWNERS.get(name, ()):
            kind = "owner"
        else:
            seen[name] += 1
            kind = "legacy" if seen[name] <= LEGACY.get(rel, {}).get(name, 0) else "violation"
        yield ("service-reference", name, where, kind)
    for name, where in qualified_calls(source, domains):
        owner = DOMAIN_OWNER.get(name)
        if owner:
            kind = "owner" if rel == owner else "violation"
        else:
            kind = "unmigrated"
            for adapter, (operations, migrated_files) in PARTIAL.items():
                if name in operations:
                    if rel == adapter:
                        kind = "owner"
                    elif rel in migrated_files:
                        kind = "violation"
                    break
        yield ("qualified-call", name, where, kind)


def violations(rel, source, domains=()):
    for _, name, where, kind in findings(rel, source, domains):
        if kind == "violation":
            yield f"client/{rel}:{where}: {name} outside its adapter"


def production_sources(root):
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root)
        if (path.is_file() and path.suffix in (".h", ".hpp", ".c", ".cc", ".cpp", ".inc")
                and "third_party" not in rel.parts and rel.parts[0] != "host" and not path.stem.endswith("_test")
                and rel.as_posix() != "ui_preview.cpp"):
            yield rel.as_posix(), path


def self_test():
    adapter = "gamehost/lifecycle.cpp"
    checks = [
        (adapter, "host::registerScript(mod, main);", 0),
        (adapter, "host::spawnVehicle(m, p, h, out);", 1),
        ("future.h", "auto f = &vimp::host::drawRect;\n f();", 1),
        ("future.h", '// host::waitScript(0);\nR"html(host::drawRect(); "spawnPed")html";', 0),
        ("future.h", 'logf("host::drawRect"); obj.drawRect(); GameRenderer::loadTexture(p);', 0),
        ("future.h", "gta :: invoke<int>(0);", 1),
        ("future.h", "vimp::host::waitScript(0); host::hasNative(1);", 2),
        ("future.h", "using namespace vimp::host;", 1),
        ("future.h", "namespace h = vimp::host;", 1),
        ("scripts.cpp", "host::beginNative(0); host::pushCell(0); host::runNative();", 3),
        ("gamehost/script_cells.cpp", "host::beginNative(0); host::pushCell(0); host::runNative();", 0),
        ("gamehost/script_cells.cpp", "host::hasNative(0);", 1),
        ("future.h", "/* host::runNative(); */ auto fn = host::registerScript;", 1),
    ]
    for rel, sample, expected in checks:
        actual = list(violations(rel, sample))
        if len(actual) != expected:
            raise RuntimeError(f"self-test {rel}: {sample!r}: expected {expected}, got {actual}")
    sample = ('// CAM::WRONG();\n ::CAM /* x */ ::\n IS_SCREEN_FADED_IN (); '
              'R"x(CAM::HIDDEN())x"; CAM::OTHER; return PED::GET_X();')
    expected = [("CAM::IS_SCREEN_FADED_IN", 2), ("PED::GET_X", 3)]
    if list(qualified_calls(sample, {"CAM", "PED"})) != expected:
        raise RuntimeError("qualified-call lexical or source location regression")
    for rel, count in (("gamehost/camera.cpp", 0), ("future.cpp", 1)):
        if len(list(violations(rel, sample, {"CAM", "PED"}))) != count:
            raise RuntimeError(f"qualified-call policy regression: {rel}")
    partial = "ENTITY::GET_ENTITY_COORDS(ped, 1);"
    for rel, expected in (("gamehost/entities.cpp", "owner"),
                          ("ui.h", "violation"), ("legacy.h", "unmigrated")):
        if list(findings(rel, partial, {"ENTITY"})) != [("qualified-call", "ENTITY::GET_ENTITY_COORDS", 1, expected)]:
            raise RuntimeError(f"partial migration regression: {rel}")
    print(f"GameHost dependency guard: {len(checks) + 6} self-tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--inventory-json", action="store_true",
                        help="print all in-scope references, classifications and source locations as JSON")
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1],
                        help="checkout to audit (e.g. a separate baseline worktree)")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    root = args.repo.resolve() / "client"
    if not root.is_dir():
        raise SystemExit("Missing client directory; cannot audit")
    catalog = json.loads((root.parent / "docs/natives-named.json").read_text(encoding="utf-8"))
    domains = {entry["name"] for entry in catalog["namespaces"]}
    if not domains or any(name.split("::")[0] not in domains for name in DOMAIN_OWNER):
        raise SystemExit("Missing or incompatible native domain catalog")
    count, failed = 0, False
    rows = []
    totals = Counter()
    for rel, path in production_sources(root):
        count += 1
        for category, name, line, kind in findings(rel, path.read_text(encoding="utf-8-sig"), domains):
            totals[(category, kind)] += 1
            if args.inventory_json:
                rows.append(dict(path=f"client/{rel}", line=line, category=category, symbol=name, status=kind))
            if kind == "violation":
                failed = True
                print(f"client/{rel}:{line}: {name} outside its adapter", file=sys.stderr)
    if not count:
        raise SystemExit("No client sources; cannot audit")
    if args.inventory_json:
        print(json.dumps({"schema": 1, "source_files": count,
                          "scope": "shipping client source, lexical references; no alias expansion or runtime proof",
                          "totals": {f"{cat}/{kind}": n for (cat, kind), n in sorted(totals.items())},
                          "legacy_ceilings": LEGACY, "sites": rows}, sort_keys=True, indent=2))
    elif not failed:
        print(f"GameHost dependency guard: {count} client source files checked")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
