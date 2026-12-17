#!/usr/bin/env python3
"""Fail when an #include crosses a forbidden layer edge (see LAYER_RULES).

A quoted include that resolves to no file fails too, unless the baseline
lists it under [unresolved]: an include nobody can resolve hides its edge.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Repo-relative include dirs, in the order of XXMI_INCLUDE_DIRS in
# cmake/windows-targets.cmake. The repo root is searched before these.
INCLUDE_DIRS = [
    "HLSLDecompiler",
    "D3D_Shaders",
    "BinaryDecompiler",
    "BinaryDecompiler/include",
    "ThirdPartyLibs/d3d12/include/directx",
    "vcpkg-installed/x64-windows-static/include",
    "vcpkg-installed/x64-windows-static/include/directxtk",
    "ThirdPartyLibs/WindowsSDK",
    "ThirdPartyLibs/CRC32C",
    "ThirdPartyLibs/utfcpp/source",
    "ThirdPartyLibs/ReShade/include",
    "ThirdPartyLibs/ReShade/res",
    "ThirdPartyLibs/ReShade/source",
    "ThirdPartyLibs/ReShade/source/d3d11",
    "ThirdPartyLibs/ReShade/source/dxgi",
]

# Longest prefix wins, so Graphics/Common and Graphics/DirectX11 stay
# separate layers although both live under Graphics/.
LAYER_DIRS = {
    "Graphics/Common": "common",
    # Logging is includable from every layer, as Graphics/Common/log.h was.
    "Core/Logging": "common",
    "Core": "core",
    "Script": "script",
    "Graphics/DirectX11": "dx11",
    "Platform/Windows/Os": "windows-os",
    "Platform/Windows/Root": "windows-root",
}

# layer -> layers it may include (itself is always allowed).
# Core and Script list neither windows layer: the portable targets stay
# OS-free. Nothing outside the composition root may include windows-root.
# Includes that resolve outside LAYER_DIRS (ThirdPartyLibs, other
# backends, system headers) are not checked.
LAYER_RULES = {
    "common": set(),
    "core": {"common"},
    "script": {"core", "common"},
    "dx11": {"core", "script", "common", "windows-os"},
    "windows-os": {"common"},
    "windows-root": {"common", "core", "script", "dx11", "windows-os"},
}

# Existing edges that predate the rules, one "file -> include" per line.
# Lines before any section header, and under [edges], are layer edges;
# lines under [unresolved] are quoted includes that resolve to no file.
# Entries only ever get removed: a new edge fails, and so does a stale entry.
BASELINE_FILE = ROOT / "tools" / "layer-baseline.txt"
EDGES_SECTION = "edges"
UNRESOLVED_SECTION = "unresolved"

SOURCE_SUFFIXES = {".h", ".hpp", ".cpp", ".inl"}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+(?:"([^"]+)"|<([^>]+)>)')


def layer_of(path: Path):
    rel = path.relative_to(ROOT).as_posix()
    for prefix in sorted(LAYER_DIRS, key=len, reverse=True):
        if rel == prefix or rel.startswith(prefix + "/"):
            return LAYER_DIRS[prefix]
    return None


def resolve(including: Path, target: str):
    # One search order for both forms: the checker needs the file a
    # header names, not the compiler's exact rule for <>.
    bases = [including.parent, ROOT, *(ROOT / d for d in INCLUDE_DIRS)]
    for base in bases:
        candidate = (base / target).resolve()
        if candidate.is_file():
            return candidate
    return None


def source_files():
    for prefix in LAYER_DIRS:
        for path in sorted((ROOT / prefix).rglob("*")):
            if path.suffix in SOURCE_SUFFIXES:
                yield path


def includes():
    """Yield (path, line number, target, quoted) for every #include."""
    for path in source_files():
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            match = INCLUDE_RE.match(line)
            if match:
                quoted = match.group(1) is not None
                yield path, number, match.group(1) or match.group(2), quoted


def findings():
    """Yield (section, baseline key, description) for each problem found."""
    for path, number, target, quoted in includes():
        rel = path.relative_to(ROOT).as_posix()
        key = f"{rel} -> {target}"
        resolved = resolve(path, target)

        # An angle include that finds no project file is a system header.
        if resolved is None:
            if quoted:
                yield UNRESOLVED_SECTION, key, f"{rel}:{number} -> {target} (unresolved)"
            continue

        layer = layer_of(path)
        target_layer = layer_of(resolved)
        if target_layer is None or target_layer == layer:
            continue
        if target_layer not in LAYER_RULES[layer]:
            yield EDGES_SECTION, key, f"{rel}:{number} -> {target} ({layer} -> {target_layer})"


def load_baseline():
    baseline = {EDGES_SECTION: set(), UNRESOLVED_SECTION: set()}
    if not BASELINE_FILE.is_file():
        return baseline
    section = EDGES_SECTION
    for line in BASELINE_FILE.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            section = line.strip("[]")
            if section not in baseline:
                raise SystemExit(f"unknown baseline section: {line}")
            continue
        baseline[section].add(line)
    return baseline


def main() -> int:
    baseline = load_baseline()
    seen = {EDGES_SECTION: set(), UNRESOLVED_SECTION: set()}
    failures = []
    for section, key, description in findings():
        seen[section].add(key)
        if key not in baseline[section]:
            failures.append(description)
    for section in seen:
        failures += [f"stale {section} baseline entry: {key}" for key in sorted(baseline[section] - seen[section])]

    for entry in failures:
        print(entry)
    if failures:
        print(f"{len(failures)} layering problem(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
