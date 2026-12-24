import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INC = os.path.join(ROOT, "client", "natives_fivem.inc")
OUT = os.path.join(ROOT, "dotnet", "CitizenFX.Core.Client", "Native")

IN_LUA = {
    "DeleteEntity", "DeleteObject", "DeletePed", "DeleteVehicle", "DisableControlAction", "GetEntityModel",
    "GetGameTimer", "GetHashKey", "GetPlayerPed", "IsPlayerDead", "NetworkGetEntityIsNetworked",
    "NetworkHasControlOfNetworkId", "NetworkIsPlayerActive", "NetworkRequestControlOfNetworkId", "SetPlayerModel",
}

PARAM = {"i": "int", "h": "InputArgument", "f": "float", "b": "bool", "a": "InputArgument", "e": "int", "v": "Vector3"}
RESULT = {"-": "void", "k": "ulong", "i": "int", "h": "uint", "f": "float", "b": "bool", "a": "int", "e": "int", "v": "Vector3"}

# Methods of the API class written by hand (API.cs and the shared part): a native named the same is not generated,
# or the class would define it twice (PLAYER_ID, named by the community batch, is PlayerId, which API.cs has).
HAND_WRITTEN = [os.path.join(OUT, "API.cs"), os.path.join(ROOT, "dotnet", "Shared", "Colshapes.cs")]
HAND_METHOD = re.compile(r"public static [\w<>?\[\]., ]+? (\w+)\(")


def hand_written():
    names = set()
    for path in HAND_WRITTEN:
        with open(path, encoding="utf-8") as f:
            names.update(HAND_METHOD.findall(f.read()))
    return names


ROW = re.compile(r'^\{"(\w+)", (0x[0-9A-F]+)ull, \'(.)\', "(\w*)"\},\s*//\s*(\w+)')


def main():
    natives = []
    with open(INC, encoding="utf-8") as f:
        for line in f:
            m = ROW.match(line)
            if m:
                natives.append((m.group(1), int(m.group(2), 16), m.group(3), m.group(4), m.group(5)))
    if len(natives) < 1000:
        sys.exit("natives_fivem.inc: only %d natives read" % len(natives))

    api = [
        "using CitizenFX.Core;",
        "",
        "namespace CitizenFX.Core.Native",
        "{",
        "    public static partial class API",
        "    {",
    ]
    hand = hand_written()
    skipped = 0
    for name, nid, ret, params, db in natives:
        if name in IN_LUA:
            continue
        if name in hand:
            skipped += 1
            continue
        rtype = RESULT[ret]
        args = ["p%d" % i for i in range(len(params))]
        decl = ", ".join("%s %s" % (PARAM[t], a) for t, a in zip(params, args))
        call = ", ".join(['"%s"' % name] + args)
        body = ("Run(%s)" if rtype == "void" else "Get<%s>(%%s)" % rtype) % call
        api.append("        public static %s %s(%s) => %s;" % (rtype, name, decl, body))
        if "v" in params:
            flat, pass_ = [], []
            for t, a in zip(params, args):
                if t == "v":
                    flat += ["float %sX" % a, "float %sY" % a, "float %sZ" % a]
                    pass_.append("new Vector3(%sX, %sY, %sZ)" % (a, a, a))
                else:
                    flat.append("%s %s" % (PARAM[t], a))
                    pass_.append(a)
            api.append("        public static %s %s(%s) => %s(%s);" % (rtype, name, ", ".join(flat),
                                                                      name, ", ".join(pass_)))
    api += ["    }", "}", ""]

    seen = set()
    hashes = [
        "namespace CitizenFX.Core.Native",
        "{",
        "    public enum Hash : ulong",
        "    {",
    ]
    for name, nid, ret, params, db in natives:
        if db in seen:
            continue
        seen.add(db)
        hashes.append("        %s = 0x%016XUL," % (db, nid))
    hashes += ["    }", "}", ""]

    os.makedirs(OUT, exist_ok=True)
    for file, lines in (("API.g.cs", api), ("Hash.g.cs", hashes)):
        with open(os.path.join(OUT, file), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines))
    print("%d natives, %d hashes (%d written by hand)" % (len(natives) - len(IN_LUA) - skipped, len(seen), skipped))


if __name__ == "__main__":
    main()
