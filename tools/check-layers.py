#!/usr/bin/env python3
"""Fail when an #include crosses a forbidden layer edge (see LAYER_RULES)."""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Longest prefix wins, so Graphics/Common and Graphics/DirectX11 stay
# separate layers although both live under Graphics/.
LAYER_DIRS = {
    "Graphics/Common": "common",
    "Core": "core",
    "Script": "script",
    "Graphics/DirectX11": "dx11",
    "Platform/Windows": "windows",
}

# layer -> layers it may include (itself is always allowed).
# Includes that resolve outside LAYER_DIRS (ThirdPartyLibs, other
# backends, system headers) are not checked.
LAYER_RULES = {
    "common": set(),
    "core": {"common"},
    "script": {"core", "common"},
    "dx11": {"core", "script", "common"},
    "windows": {"common", "core", "script", "dx11"},
}

# Existing edges that predate the rules, one "file -> include" per line.
# Entries only ever get removed: a new edge fails, and so does a stale entry.
BASELINE_FILE = ROOT / "tools" / "layer-baseline.txt"

SOURCE_SUFFIXES = {".h", ".hpp", ".cpp", ".inl"}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')


def layer_of(path: Path):
    rel = path.relative_to(ROOT).as_posix()
    for prefix in sorted(LAYER_DIRS, key=len, reverse=True):
        if rel == prefix or rel.startswith(prefix + "/"):
            return LAYER_DIRS[prefix]
    return None


def resolve(including: Path, target: str):
    for base in (including.parent, ROOT):
        candidate = (base / target).resolve()
        if candidate.is_file():
            return candidate
    return None


def source_files():
    for prefix in LAYER_DIRS:
        for path in sorted((ROOT / prefix).rglob("*")):
            if path.suffix in SOURCE_SUFFIXES:
                yield path


def edges():
    for path in source_files():
        layer = layer_of(path)
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            match = INCLUDE_RE.match(line)
            if not match:
                continue
            resolved = resolve(path, match.group(1))
            target_layer = layer_of(resolved) if resolved else None
            if target_layer is None or target_layer == layer:
                continue
            if target_layer not in LAYER_RULES[layer]:
                rel = path.relative_to(ROOT).as_posix()
                yield f"{rel} -> {match.group(1)}", f"{rel}:{number} -> {match.group(1)} ({layer} -> {target_layer})"


def load_baseline():
    if not BASELINE_FILE.is_file():
        return set()
    lines = BASELINE_FILE.read_text(encoding="utf-8").splitlines()
    return {line for line in lines if line and not line.startswith("#")}


def main() -> int:
    baseline = load_baseline()
    seen = set()
    failures = []
    for key, description in edges():
        seen.add(key)
        if key not in baseline:
            failures.append(description)
    failures += [f"stale baseline entry: {key}" for key in sorted(baseline - seen)]

    for entry in failures:
        print(entry)
    if failures:
        print(f"{len(failures)} layering problem(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
