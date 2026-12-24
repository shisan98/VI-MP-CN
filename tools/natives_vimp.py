"""VI:MP's own changes to ViceHook's NativeDB, from tools/natives_vimp_names.json. Shared by
tools/gen_fivem_natives.py and tools/gen_docs_catalog.py so both see the same names.

- "corrections": natives the NativeDB names wrongly. Each gets its right name, or goes back to unnamed
  (_0x<hash>) when "name" is null. Only add one with evidence, written in "how".
- "param_types": parameters the NativeDB has wrong for a native it names right.
- "aliases": a second name for a native the NativeDB already names; both can be called.
- "natives": names for natives the NativeDB leaves unnamed. One with "by" came from a contributor: it can also have
  "from", "via" and "source_confidence" as below, and scripts can still call it as N_0x<hash>.
- "community": names a contributor (in "contributors") brought for natives the NativeDB leaves unnamed. They are marked
  confidence "community" with "by" (the contributor), "from" and "via" (the projects in "sources" the name comes from)
  and "source_confidence", and keep their unnamed name as "unnamed_alias", so scripts that call them as N_0x<hash>
  still work.
"""
import json
import pathlib

NAMES = pathlib.Path(__file__).with_name("natives_vimp_names.json")


def load():
    return json.loads(NAMES.read_text(encoding="utf-8"))


def apply(natives, src_name, ours=None):
    """Changes `natives` (name -> entry, as in ViceHook's natives-<build>.json) in place.
    Entries VI:MP named or corrected are marked confidence "vimp" with their "vimp_how"."""
    ours = ours or load()
    for nid, v in ours.get("corrections", {}).items():
        old = next((k for k, e in natives.items() if int(e["id"], 16) == int(nid, 16)), None)
        if old is None:
            raise SystemExit(f"natives_vimp_names.json: correction {nid} is not in {src_name}")
        if old != v["was"]:
            raise SystemExit(f"natives_vimp_names.json: correction {nid} is {old} in {src_name}, not {v['was']}")
        entry = dict(natives.pop(old))
        name = v["name"] or f"_0x{int(nid, 16):016X}"
        if name in natives:
            raise SystemExit(f"natives_vimp_names.json: correction {nid}: {name} is already another native")
        for key in ("namespace", "params"):
            if key in v:
                entry[key] = v[key]
        if v["name"]:
            entry["confidence"] = "vimp"
            entry["vimp_how"] = v.get("how", "")
        else:
            entry.pop("confidence", None)
        natives[name] = entry
    for name, override in ours.get("result_types", {}).items():
        entry = natives.get(name)
        if entry is None or int(entry["id"], 16) != int(override["id"], 16):
            raise SystemExit(f"natives_vimp_names.json: result override for {name} does not match {src_name}")
        natives[name] = dict(entry, ret=override["ret"])
    for name, override in ours.get("param_types", {}).items():
        entry = natives.get(name)
        if entry is None or int(entry["id"], 16) != int(override["id"], 16):
            raise SystemExit(f"natives_vimp_names.json: parameter override for {name} does not match {src_name}")
        natives[name] = dict(entry, params=override["params"])
    for alias, v in ours.get("aliases", {}).items():
        name = next((k for k, e in natives.items() if int(e["id"], 16) == int(v["id"], 16)), None)
        if name is None:
            raise SystemExit(f"natives_vimp_names.json: alias {alias}: {v['id']} is not in {src_name}")
        if alias in natives:
            raise SystemExit(f"natives_vimp_names.json: alias {alias} is already another native")
        natives[name] = dict(natives[name], aliases=natives[name].get("aliases", []) + [alias])
    for nid, v in ours["natives"].items():
        unnamed = f"_0x{int(nid, 16):016X}"
        old = next((k for k in natives if k.upper() == unnamed.upper()), None)
        if old is None:
            raise SystemExit(f"natives_vimp_names.json: {nid} is not an unnamed native in {src_name}")
        entry = dict(natives.pop(old))
        entry["params"] = v.get("params", entry.get("params", []))
        if "namespace" in v:
            entry["namespace"] = v["namespace"]
        entry["confidence"] = "vimp"
        entry["vimp_how"] = v.get("how", "")
        if v.get("by"):
            if v["by"] not in ours.get("contributors", {}):
                raise SystemExit(f"natives_vimp_names.json: {nid}: {v['by']} is not in contributors")
            entry["by"] = v["by"]
            entry["unnamed_alias"] = old
            for k in ("from", "via", "source_confidence"):
                if v.get(k):
                    entry[k] = v[k]
        natives[v["name"]] = entry
    contributors = ours.get("contributors", {})
    sources = ours.get("sources", {})
    for nid, v in ours.get("community", {}).items():
        if v["by"] not in contributors:
            raise SystemExit(f"natives_vimp_names.json: community {nid}: {v['by']} is not in contributors")
        for s in v.get("from", []) + ([v["via"]] if v.get("via") else []):
            if s not in sources:
                raise SystemExit(f"natives_vimp_names.json: community {nid}: {s} is not in sources")
        unnamed = f"_0x{int(nid, 16):016X}"
        old = next((k for k in natives if k.upper() == unnamed.upper()), None)
        if old is None:
            raise SystemExit(f"natives_vimp_names.json: community {nid} is not an unnamed native in {src_name}")
        if v["name"] in natives:
            raise SystemExit(f"natives_vimp_names.json: community {nid}: {v['name']} is already another native")
        entry = dict(natives.pop(old))
        if "namespace" in v:
            entry["namespace"] = v["namespace"]
        entry["confidence"] = "community"
        entry["by"] = v["by"]
        for k in ("from", "via", "source_confidence"):
            if v.get(k):
                entry[k] = v[k]
        entry["unnamed_alias"] = old
        natives[v["name"]] = entry
    return natives
