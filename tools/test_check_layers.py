#!/usr/bin/env python3
"""Checks that check-layers.py reports an include nobody can resolve."""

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


if __name__ == "__main__":
    sys.exit(unittest.main())
