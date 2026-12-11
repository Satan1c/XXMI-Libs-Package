# Building XXMI DLL

## Requirements

- Windows 10 or Windows 11 (x64)
- Visual Studio 2022 or Visual Studio 2022 Build Tools with the following components:
  - ***Desktop development with C++** workload
  - **MSVC v143** C++ build tools
  - **Windows 10 SDK** or **Windows 11 SDK**
- [Git for Windows](https://git-scm.com/download/win)
- Internet access for the initial dependency download

## Clone the Repository

Clone the repository using Git, including its submodules:

```powershell
git clone --branch master --recurse-submodules https://github.com/SpectrumQT/XXMI-Libs-Package.git
cd XXMI-Libs-Package
```

**Important:** Use a normal, full Git clone. Do not use GitHub's **Download ZIP** option or a shallow clone (`--depth 1`). Submodules restoration and version generation requires valid Git metadata.

The `master` branch is the recommended starting point for a standard build. Use another branch only when you specifically intend to build that branch's development state.

## Build in Visual Studio (kept, not used by CI)

> **Note:** CI builds with the CMake presets below; this solution is kept for manual use.

1. Open `StereovisionHacks.sln` in Visual Studio 2022.
2. Select the `x64` platform.
3. Select one of the following configurations:
   - `Release` — optimized release build.
   - `Zip Release` — optimized release configuration for packaging.
   - `Debug` — debug build with additional diagnostics.
4. Select **Build → Build Solution**.

### Automatic Dependency Restoration

The project automatically checks and restores its dependencies before compiling.

On the first build, this process:

1. Initializes and updates the Git submodules at their pinned commits.
2. Clones the vcpkg repository and checks out the revision pinned in `vcpkg.json`.
3. Bootstraps vcpkg.
4. Builds and installs the required native dependencies.
5. Generates the version header from the repository's Git metadata.
6. Continues with the normal compilation and linking process.

The first build requires internet access and takes longer while vcpkg downloads and builds the dependencies.

Dependencies are installed locally in `vcpkg-installed/`, while the vcpkg checkout is stored in `.tools/vcpkg/`.

Subsequent builds check the dependency state and skip restoration when the pinned inputs and installed libraries are already up to date.

## Build with CMake (build path)

Requires CMake 3.21+ and Visual Studio 2022 (or Build Tools) — the CMake
Visual Studio generator selects the toolset itself; no Developer prompt
needed.

Configure once:

```powershell
cmake --preset windows-release
```

Build (choose one configuration; the configure step is shared, multi-config):

```powershell
cmake --build --preset windows-debug
cmake --build --preset windows-release
cmake --build --preset windows-zip-release
```

The release zip also ships `3dmloader.dll` (InjectorLib), which the
`.vcxproj` builds with the ClangCL toolset. The toolset is fixed per configure,
so it has its own preset: `make zip-release` builds both, or run
`cmake --preset windows-zip-release-injector` and
`cmake --build --preset windows-zip-release-injector` for the loader alone.

Dependencies and the version header are restored/generated automatically
before the first compile of each target (same fingerprint-cached logic as
the Visual Studio path). To skip both (e.g. in CI after a one-time restore):

```powershell
cmake --preset windows-release -DXXMI_SKIP_DEPS_RESTORE=ON -DXXMI_SKIP_VERSION_GEN=ON
```

Outputs land in the same directories as the Visual Studio/MSBuild path
(see Build Output below).

To restore dependencies without compiling:

```powershell
.\tools\restore-deps.ps1
```

This step is optional when building through Visual Studio or the CMake presets, because dependency restoration is already integrated into the normal build process.

On Linux, `make test` builds and runs the portable test suite with the `portable-gcc` preset; set `PRESET=portable-clang` to use clang++. CI runs the same presets.

## Dependencies

The project uses two Git submodules:

- **DirectX-Headers** — Microsoft DirectX headers.
- **utfcpp** — UTF-8 conversion and string handling.

Native package dependencies are managed through the pinned vcpkg manifest:

- DirectXTK, with XAudio 2.9 support
- DirectXTex
- MinHook
- PCRE2, with JIT enabled

Dependency versions, the vcpkg baseline, and build options are maintained in `vcpkg.json`, `vcpkg-configuration.json`, and `vcpkg-overlays/`.

Do not manually replace these dependencies with arbitrary versions. Update the pinned configuration when intentionally changing dependency versions.

## Build Output

The compiled DLL and supporting files are placed in the corresponding configuration directory:

| Configuration | Output directory |
|---|---|
| Debug | `x64/Debug/` |
| Release | `x64/Release/` |
| Zip Release | `x64/Zip Release/` |

The main Direct3D 11 library is named `d3d11.dll`. Each configuration directory also contains the corresponding import library. The DirectX 12 library is built into a `d3d12/` subdirectory of the configuration directory: `x64/<Config>/d3d12/`.
