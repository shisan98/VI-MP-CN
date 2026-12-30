#!/usr/bin/env python3
"""No-game regression for the generated SDK, using an installed LuaLS executable."""
import argparse
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.parse import unquote, urlsplit

sys.dont_write_bytecode = True
import gen_luals_sdk as gen

EXAMPLE = gen.ROOT / "examples/luals-resource"


class MetadataTest(unittest.TestCase):
    def test_callback_globals_are_side_specific(self):
        lib = gen.generate(gen.read_json("tools/vimp_api_docs.json"))
        self.assertIn("---@class (exact) VimpCallbackOptions", lib["shared"])
        for field in ("name string", "timeout? integer", "cooldown? integer"):
            self.assertIn(f"---@field {field} ", lib["shared"])
        for side, other in [("client", "server"), ("server", "client")]:
            for name in (f"Register{side.title()}Callback", f"Trigger{other.title()}Callback",
                         f"Trigger{other.title()}CallbackAwait"):
                declaration = f"function {name}("
                self.assertIn(declaration, lib[side])
                self.assertNotIn(declaration, lib["shared"] + lib[other])
                signature = lib[side].split(declaration, 1)[0].rsplit("\n\n", 1)[-1]
                expected = "string" if name.startswith("Register") else "string|VimpCallbackOptions"
                self.assertIn(f"---@param name {expected} ", signature)

    def test_new_undocumented_global_would_fail_the_check(self):
        with patch.object(gen, "load_prelude_globals", return_value={"NewPublicNative": {"client"}, "Wait": {"shared"}}):
            self.assertEqual(gen.undocumented(gen.read_json("tools/vimp_api_docs.json")), ["NewPublicNative"])

    def test_generated_names_and_scope(self):
        api = gen.read_json("tools/vimp_api_docs.json")
        lib = gen.generate(api)
        self.assertEqual(lib, gen.generate(api))
        self.assertIn("---@return VimpModelKey", lib["shared"])
        self.assertIn("---@param model VimpModelKey|string", lib["client"])
        self.assertRegex(lib["client"], r"---@return string\|nil .*\nfunction GetCurrentServerEndpoint\(\) end")
        self.assertNotIn("GetCurrentServerEndpoint", lib["shared"] + lib["server"])
        self.assertRegex(lib["shared"], r"---@return integer .*\nfunction GetGameBuildNumber\(\) end")
        for shape in ("Circle", "Sphere", "Cylinder", "Cuboid", "Rectangle", "Polygon"):
            self.assertRegex(lib["shared"], rf"---@return integer .*\nfunction CreateColshape{shape}\(")
            self.assertRegex(lib["shared"], rf"---@return boolean .*\nfunction IsColshape{shape}\(shape\) end")
            self.assertRegex(lib["shared"], rf"---@return number\|nil .*\nfunction GetColshape{shape}Data\(shape\) end")
        self.assertIn("function PlayerPedId()", lib["client"])
        self.assertNotIn("function PlayerPedId(", lib["shared"] + lib["server"])
        self.assertNotIn("function DropPlayer(", lib["shared"] + lib["client"])
        self.assertIn("function DropPlayer(", lib["server"])
        self.assertNotIn("function N_0x", lib["client"])


def run_luals(binary: str, root: pathlib.Path, temp: pathlib.Path) -> tuple[subprocess.CompletedProcess, dict]:
    temp.mkdir()
    report = temp / "diagnostics.json"
    result = subprocess.run(
        [binary, f"--check={root}", "--checklevel=Warning", "--check_format=json",
         f"--check_out_path={report}", f"--logpath={temp / 'logs'}", f"--metapath={temp / 'meta'}"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30, check=False,
    )
    # A real LuaLS check always writes the report, including when there are no
    # diagnostics. Do not infer success from colored/localized terminal text.
    if not report.is_file():
        raise AssertionError(f"LuaLS did not produce a diagnostic report ({result.returncode}):\n{result.stdout}")
    data = json.loads(report.read_text(encoding="utf-8"))
    if data == []:  # LuaLS may serialize an empty result table as an array.
        data = {}
    if not isinstance(data, dict):
        raise AssertionError(f"Unexpected LuaLS report structure: {data!r}")
    return result, data


def validate(binary: str):
    negative = {
        "client": ("DropPlayer(7, 'not a client API')\nSetPlayerModel(0, {})\n"
                   "RegisterClientCallback({ name = 'ready' }, function() end)\n",
                   [(0, "undefined-global"), (1, "param-type-mismatch"), (2, "param-type-mismatch")]),
        "server": ("PlayerPedId()\nSetNuiFocus(true, true)\n"
                   "TriggerClientCallbackAwait(42, 7)\n",
                   [(0, "undefined-global"), (1, "undefined-global"), (2, "param-type-mismatch")]),
        "shared": ("PlayerPedId()\nDropPlayer(7, 'not shared')\n",
                   [(0, "undefined-global"), (1, "undefined-global")]),
    }
    model = (
        "---@type VimpModelKey\n"
        "local key = 0xFEDCBA9876543210\n"
        "SetPlayerModel(0, key)\n"
        "SetPlayerModel(0, '0xFEDCBA9876543210')\n"
    )
    with tempfile.TemporaryDirectory(prefix="vimp-luals-") as td:
        tmp = pathlib.Path(td)
        shutil.copytree(gen.OUTPUT, tmp / "sdk/luals")
        target = tmp / "examples/luals-resource"
        shutil.copytree(EXAMPLE, target)
        (target / "client/model_key.lua").write_text(model, encoding="utf-8")
        for side, (bad, expected) in negative.items():
            root = target / side
            if side != "shared":
                trigger, peer = ("TriggerClientCallback", ", 7") if side == "server" else ("TriggerServerCallback", "")
                calls = (
                    "---@type VimpCallbackOptions\n"
                    "local opts = { name = 'ready', timeout = 1500, cooldown = 300 }\n"
                    f"{trigger}(opts{peer}, function() end)\n"
                    f"{trigger}('ready'{peer}, function() end)\n"
                    f"{trigger}Await({{ name = 'ready' }}{peer})\n"
                    f"{trigger}Await('ready'{peer})\n"
                )
                (root / "callbacks.lua").write_text(calls, encoding="utf-8")
            good, report = run_luals(binary, root, tmp / f"{side}-good")
            if good.returncode or report:
                raise AssertionError(f"{side} example unexpectedly failed: {report!r}\n{good.stdout}")
            (root / "negative.lua").write_text(bad, encoding="utf-8")
            wrong, report = run_luals(binary, root, tmp / f"{side}-negative")
            diagnostics = sorted(
                (pathlib.PurePosixPath(unquote(urlsplit(uri).path)).name, d["range"]["start"]["line"], d["code"])
                for uri, issues in report.items()
                for d in issues
            )
            want = [("negative.lua", line, code) for line, code in expected]
            if wrong.returncode != 1 or len(report) != 1 or diagnostics != want:
                raise AssertionError(
                    f"{side} negative fixture: expected {want!r}, got {diagnostics!r} "
                    f"(exit {wrong.returncode})\n{wrong.stdout}"
                )
            print(f"{side}: clean normal fixture; {len(expected)} incorrect lines flagged "
                  f"({', '.join(sorted({code for _, code in expected}))})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lua-language-server", help="optional path to the LuaLS checker binary")
    args = parser.parse_args()
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(MetadataTest))
    if not result.wasSuccessful():
        return 1
    if args.lua_language_server:
        validate(args.lua_language_server)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
