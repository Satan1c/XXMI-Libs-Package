#!/usr/bin/env python3
"""Checks check-layers.py: unresolved includes, unlayered files and the layer rules."""

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / "check-layers.py"


def load_checker():
    spec = importlib.util.spec_from_file_location("check_layers", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class UnresolvedIncludeTests(unittest.TestCase):
    def setUp(self):
        self.checker = load_checker()
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name).resolve()
        (root / "Core").mkdir()
        (root / "Core" / "a.cpp").write_text('#include "missing.h"\n#include <vector>\n')
        self.checker.ROOT = root
        self.checker.LAYER_DIRS = {"Core": "core"}
        self.checker.LAYER_RULES = {"core": set()}

    def tearDown(self):
        self.tmp.cleanup()

    def test_quoted_include_resolves_through_include_dir(self):
        self.checker.INCLUDE_DIRS = ["Shared"]
        (self.checker.ROOT / "Shared").mkdir()
        (self.checker.ROOT / "Shared" / "shared.h").write_text("")
        (self.checker.ROOT / "Core" / "a.cpp").write_text('#include "shared.h"\n')

        self.assertEqual(list(self.checker.findings()), [])

    def test_quoted_include_is_reported_and_angle_system_include_is_not(self):
        found = list(self.checker.findings())

        self.assertEqual(
            [(section, key) for section, key, _ in found],
            [("unresolved", "Core/a.cpp -> missing.h")],
        )


class WindowsLayerTests(unittest.TestCase):
    def setUp(self):
        self.checker = load_checker()
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name).resolve()
        self.checker.ROOT = self.root
        self.checker.INCLUDE_DIRS = []
        self.checker.LAYER_DIRS = {
            "Graphics/Common": "common",
            "Core": "core",
            "Script": "script",
            "Graphics/DirectX11": "dx11",
            "Platform/Windows/Os": "windows-os",
            "Platform/Windows/Root": "windows-root",
        }
        self.checker.LAYER_RULES = load_checker().LAYER_RULES
        for directory in self.checker.LAYER_DIRS:
            (self.root / directory).mkdir(parents=True)
            (self.root / directory / "x.h").write_text("")

    def tearDown(self):
        self.tmp.cleanup()

    def edge(self, includer: str, included: str):
        """Layer violations reported for includer including included."""
        source = self.root / includer / "a.cpp"
        source.write_text(f'#include "{included}/x.h"\n')
        found = [description for section, _, description in self.checker.findings() if section == "edges"]
        source.unlink()
        return found

    def test_dx11_may_include_os(self):
        self.assertEqual(self.edge("Graphics/DirectX11", "Platform/Windows/Os"), [])

    def test_os_may_include_common(self):
        self.assertEqual(self.edge("Platform/Windows/Os", "Graphics/Common"), [])

    def test_root_may_include_every_layer(self):
        for included in ("Graphics/Common", "Core", "Script", "Graphics/DirectX11", "Platform/Windows/Os"):
            self.assertEqual(self.edge("Platform/Windows/Root", included), [], included)

    def test_dx11_may_not_include_root(self):
        self.assertEqual(len(self.edge("Graphics/DirectX11", "Platform/Windows/Root")), 1)

    def test_os_may_not_include_root_dx11_or_script(self):
        for included in ("Platform/Windows/Root", "Graphics/DirectX11", "Script", "Core"):
            self.assertEqual(len(self.edge("Platform/Windows/Os", included)), 1, included)

    def test_portable_layers_may_include_neither_windows_layer(self):
        for includer in ("Core", "Script"):
            for included in ("Platform/Windows/Os", "Platform/Windows/Root"):
                self.assertEqual(len(self.edge(includer, included)), 1, f"{includer} -> {included}")


class ModuleRuleTests(unittest.TestCase):
    """Runs the shipped LAYER_DIRS and LAYER_RULES against a scratch tree."""

    def setUp(self):
        self.checker = load_checker()
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name).resolve()
        self.checker.ROOT = self.root
        self.checker.INCLUDE_DIRS = []

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel: str, text: str = ""):
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def edges(self):
        return [description for section, _, description in self.checker.findings() if section == "edges"]

    def test_rules_are_acyclic(self):
        rules = self.checker.LAYER_RULES
        done, active = set(), []

        def visit(layer):
            self.assertNotIn(layer, active, f"cycle: {' -> '.join(active + [layer])}")
            if layer in done:
                return
            active.append(layer)
            for dependency in sorted(rules[layer] - {layer}):
                visit(dependency)
            active.pop()
            done.add(layer)

        for layer in sorted(rules):
            visit(layer)

    def test_every_layer_has_rules_and_every_rule_target_is_a_layer(self):
        layers = set(self.checker.LAYER_DIRS.values())

        self.assertEqual(layers, set(self.checker.LAYER_RULES))
        for allowed in self.checker.LAYER_RULES.values():
            self.assertLessEqual(allowed, layers)

    def test_core_may_not_include_hlsl_decompiler(self):
        self.write("HLSLDecompiler/DecompileHLSL.h")
        self.write("Core/State/RuntimeGlobals.h", '#include "../../HLSLDecompiler/DecompileHLSL.h"\n')

        self.assertEqual(len(self.edges()), 1)

    def test_backslash_include_resolves_like_a_forward_slash_one(self):
        self.write("Injector/InjectionCheck.h")
        self.write("InjectorLib/a.cpp", '#include "..\\Injector\\InjectionCheck.h"\n')
        self.write("Platform/Windows/Os/a.cpp", '#include "..\\..\\..\\Injector\\InjectionCheck.h"\n')

        found = list(self.checker.findings())

        self.assertEqual([section for section, _, _ in found], ["edges"])
        self.assertIn("windows-os -> injector", found[0][2])

    def test_file_in_no_layer_is_reported(self):
        self.write("Orphan/a.cpp")
        self.write("Core/a.cpp")

        self.assertEqual(
            [path.relative_to(self.root).as_posix() for path in self.checker.unlayered_files()],
            ["Orphan/a.cpp"],
        )

    def test_excluded_trees_are_not_reported_as_unlayered(self):
        for rel in ("tests/a.cpp", "ThirdPartyLibs/x/a.h", "build/a.cpp", "cmake-build-debug/a.cpp", "Core/x64/a.h"):
            self.write(rel)

        self.assertEqual(self.checker.unlayered_files(), [])


if __name__ == "__main__":
    sys.exit(unittest.main())
