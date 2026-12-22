#!/usr/bin/env python3
"""Fail when an #include crosses a forbidden layer edge (see LAYER_RULES).

A quoted include that resolves to no file fails too, unless the baseline
lists it under [unresolved]: an include nobody can resolve hides its edge.
"""

import os
import re
import sys
from fnmatch import fnmatch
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
    "ThirdPartyLibs/d3d911on12/include",
    "vcpkg-installed/x64-windows-static/include",
    "vcpkg-installed/x64-windows-static/include/directxtk",
    "ThirdPartyLibs/WindowsSDK",
    "ThirdPartyLibs/CRC32C",
    "ThirdPartyLibs/utfcpp/source",
    "ThirdPartyLibs/ReShade/include",
    "ThirdPartyLibs/ReShade/res",
    "ThirdPartyLibs/ReShade/source",
    "ThirdPartyLibs/ReShade/source/d3d11",
    "ThirdPartyLibs/ReShade/source/d3d12",
    "ThirdPartyLibs/ReShade/source/dxgi",
]

# Longest prefix wins, so Core/Logging stays common inside Core.
LAYER_DIRS = {
    "Common": "common",
    # Logging is includable from every layer, like Common/log.h.
    "Core/Logging": "common",
    "Core": "core",
    "Script": "script",
    "HLSLDecompiler": "hlsl-decompiler",
    # A standalone tool with its own project, so it is not part of the DLL layers.
    "HLSLDecompiler/cmd_Decompiler": "cmd-decompiler",
    "BinaryDecompiler": "binary-decompiler",
    "D3D_Shaders": "d3d-shaders",
    "Graphics/DirectX11": "dx11",
    "Graphics/DXGI": "dxgi",
    "Injector": "injector",
    "InjectorLib": "injector-lib",
    "Platform/Windows/Os": "windows-os",
    "Platform/Windows/Profiling": "windows-profiling",
    "Platform/Windows/Sound": "windows-sound",
    "Platform/Windows/Root": "windows-root",
}

# Not subject to layering: tests, vendored code and build output. Anything
# else holding a C++ file that LAYER_DIRS does not cover is reported.
# Patterns match the first path component under the repo root.
EXCLUDED_TOP_DIRS = ("tests", "ThirdPartyLibs", "build", "cmake-build-*", "vcpkg-installed", ".*")
# Visual Studio output directories, matched at any depth.
EXCLUDED_BUILD_DIRS = {"x64", "Debug", "Release", "Zip Release"}

# layer -> layers it may include (itself is always allowed).
# Core and Script list neither windows layer: the portable targets stay
# OS-free. Nothing outside the composition root may include windows-root.
# Includes that resolve outside LAYER_DIRS (ThirdPartyLibs, other
# backends, system headers) are not checked.
LAYER_RULES = {
    "common": set(),
    "core": {"common"},
    "script": {"core", "common"},
    "hlsl-decompiler": {"core", "common", "binary-decompiler"},
    "cmd-decompiler": {"hlsl-decompiler", "core", "common"},
    "binary-decompiler": {"core", "common"},
    "d3d-shaders": {"core", "common"},
    "dx11": {"core", "script", "common", "windows-os", "windows-sound", "hlsl-decompiler", "d3d-shaders", "windows-profiling"},
    "dxgi": {"dx11", "core", "common"},
    "injector": {"common"},
    "injector-lib": {"injector"},
    "windows-os": {"common", "windows-profiling"},
    "windows-profiling": {"core", "common"},
    "windows-sound": {"core", "common", "script"},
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
    # Windows-only spellings such as "..\\Injector\\x.h" still name a file.
    target = target.replace("\\", "/")
    for base in bases:
        candidate = (base / target).resolve()
        if candidate.is_file():
            return candidate
    return None


def is_excluded(rel: Path):
    if any(fnmatch(rel.parts[0], pattern) for pattern in EXCLUDED_TOP_DIRS):
        return True
    return any(part in EXCLUDED_BUILD_DIRS for part in rel.parts[:-1])


def all_source_files():
    """Every first-party C++ file under ROOT, sorted, without the excluded trees."""
    found = []
    for directory, _, names in os.walk(ROOT):
        for name in names:
            path = Path(directory) / name
            if path.suffix in SOURCE_SUFFIXES and not is_excluded(path.relative_to(ROOT)):
                found.append(path)
    return sorted(found)


def source_files():
    return (path for path in all_source_files() if layer_of(path) is not None)


def unlayered_files():
    return [path for path in all_source_files() if layer_of(path) is None]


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

    failures += [f"{path.relative_to(ROOT).as_posix()}: belongs to no layer" for path in unlayered_files()]

    for entry in failures:
        print(entry)
    if failures:
        print(f"{len(failures)} layering problem(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
