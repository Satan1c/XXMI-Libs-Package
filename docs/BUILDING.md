# Building XXMI DLL

## Requirements

- Windows 10 or Windows 11 (x64)
- Visual Studio 2022 or Visual Studio 2022 Build Tools with the following components:
  - **Desktop development with C++** workload
  - **MSVC v143** C++ build tools
  - **Windows 10 SDK** or **Windows 11 SDK**
  - **C++ Clang Compiler for Windows** and **MSBuild support for LLVM (clang-cl) toolset**, for `3dmloader.dll` in Zip Release
- [Git for Windows](https://git-scm.com/download/win)
- CMake 3.21+ and GNU make, for the make targets only
- Internet access for the initial dependency download

## Clone the Repository

Clone the repository using Git, including its submodules:

```powershell
git clone --recurse-submodules https://github.com/SpectrumQT/XXMI-Libs-Package.git
cd XXMI-Libs-Package
```

**Important:** Use a normal, full Git clone. Do not use GitHub's **Download ZIP** option or a shallow clone (`--depth 1`). Restoring the submodules and generating the version need valid Git metadata with a version tag such as `v1.4.0` in the branch's history.

This page describes a branch that has `Makefile` and `CMakePresets.json` in its root folder. If the branch you checked out does not have them, the `make` commands fail: switch to a branch that has them, or follow the `docs/BUILDING.md` of your branch.

## Build in Visual Studio (kept, not used by CI)

> **Note:** CI builds with the CMake presets below; this solution is kept for manual use.

1. Open `StereovisionHacks.sln` in Visual Studio 2022.
2. Select the `x64` platform.
3. Select one of the following configurations:
   - `Release` - optimized release build.
   - `Zip Release` - optimized release configuration for packaging.
   - `Debug` - debug build with additional diagnostics.
4. Select **Build → Build Solution**.

The solution builds `d3d11.dll` and `3dmloader.dll`. Debug and Release also build the console loader, `3DMigoto Loader.exe`; no make target builds it.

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

Later builds still update the submodules and write the version header, but skip the vcpkg steps when the pinned inputs and installed libraries are up to date. Pass `/p:SkipVcpkgRestore=true` to MSBuild to skip the restore script.

## Build with make (CMake presets)

Requires CMake 3.21+, GNU make and Visual Studio 2022 (or Build Tools) - the
CMake Visual Studio generator selects the toolset itself; no Developer prompt
needed.

Build (choose one configuration; each target configures its preset first):

```powershell
make windows-debug
make windows-release
make windows-zip-release
```

These targets build `d3d11.dll` only. The release zip also ships `3dmloader.dll` (InjectorLib), which Zip Release builds with the ClangCL toolset.
The toolset is fixed per configure, so the loader has its own preset:
`make zip-release` builds both DLLs, and `make windows-zip-release-injector` builds the loader alone.

Each build of `d3d11.dll` first runs the dependency restore and writes the version header.
The restore skips the vcpkg steps when the pinned inputs and libraries are up to date; the header is written every time.
`3dmloader.dll` needs neither step.

To skip both (e.g. in CI, which runs them as separate steps), pass the flags to the `d3d11` target:

```powershell
make d3d11 WIN_FLAGS="-DXXMI_SKIP_DEPS_RESTORE=ON -DXXMI_SKIP_VERSION_GEN=ON"
```

`d3d11` builds the `windows-release` preset; pass `WIN_PRESET=windows-zip-release` or `WIN_PRESET=windows-debug` for another one.
The two flags apply to that command only: the next `make` without them runs both steps again.

Outputs land in the same directories as the Visual Studio/MSBuild path
(see Build Output below).

To restore dependencies without compiling:

```powershell
.\tools\restore-deps.ps1
```

`-Force` restores even when everything is up to date. `-VcpkgRoot <path>` uses another vcpkg checkout; the script switches it to the pinned revision.

This step is optional when building through Visual Studio or the CMake presets, because dependency restoration is already integrated into the normal build process.

## Tests

The Core and Script layers build without Windows. On Linux, with CMake 3.21+ and a C++20 compiler:

| Command | Effect |
|---|---|
| `make test` | Builds and runs the CTest suite in `tests/core` and `tests/script` with AddressSanitizer and UBSan. `make sanitize` is the same. |
| `make test PRESET=portable-clang` | The same with clang++. The default, `portable-gcc`, uses g++. |
| `make layers` | Checks which layer may include which (needs Python 3). |
| `make all` | Builds the libraries and tests without sanitizers and does not run them. |
| `make clean` | Deletes `build/`. |

`JOBS` sets the number of parallel compile jobs (default 8).
CMake options: `XXMI_BUILD_TESTS` and `XXMI_SANITIZERS` (both on by default, off in the Windows presets), and `XXMI_OUTPUT_ROOT` (default `x64`).

## Continuous Integration

- `build.yml` runs on pushes to `refactor/master` and `refactor/dev`, and when started by hand. It builds Release and Zip Release, runs `make layers` and `make test` with both compilers on Linux, and runs `NarrowTextTests` with MSVC. The Zip Release DLLs are kept for 7 days as the artifact `XXMI-Package-<branch>`, with `-` for each `/` in the branch name.
- `zip-release.yml` runs on a pushed `v*` tag. It publishes `XXMI-PACKAGE-<tag>.zip` as a GitHub prerelease. The zip holds `d3d11.dll`, `3dmloader.dll` and `d3dcompiler_47.dll`.

## Dependencies

The project uses one Git submodule:

- **utfcpp** — UTF-8 conversion and string handling.

Native package dependencies are managed through the pinned vcpkg manifest:

- DirectXTK, with XAudio 2.9 support
- DirectXTex
- MinHook
- PCRE2, with JIT enabled

Dependency versions, the vcpkg baseline, and build options are maintained in `vcpkg.json`, `vcpkg-configuration.json`, and `vcpkg-overlays/`.

ReShade, CRC32C, dr_libs and one Windows SDK header are stored in `ThirdPartyLibs/`. The DLL is built as C++20; the ReShade and CRC32C sources are built as C++17.

Do not manually replace these dependencies with arbitrary versions. Update the pinned configuration when intentionally changing dependency versions.

## Build Output

The compiled DLL and supporting files are placed in the corresponding configuration directory:

| Configuration | Output directory |
|---|---|
| Debug | `x64/Debug/` |
| Release | `x64/Release/` |
| Zip Release | `x64/Zip Release/` |

| File | Built by |
|---|---|
| `d3d11.dll` and its import library | Every configuration |
| `3dmloader.dll` | The solution, `make zip-release` and `make windows-zip-release-injector` |
| `3DMigoto Loader.exe` | The solution, in Debug and Release |
| `d3dcompiler_47.dll` and the sample `d3dx.ini` | Copied from `Dependencies/` after `d3d11.dll` is built |
| `.pdb` files | Debug and Release only |
