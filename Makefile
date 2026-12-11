# Thin wrapper around the CMake presets for the portable layers (Core, Script,
# Graphics/Common, Vulkan skeleton, DX12 script backend) and their CTest
# suite. CI runs the same targets (.github/workflows), so a local build is
# the CI build. The windows-* presets build the DLLs and only work on a
# Windows host.
#
# Build dirs build/<preset> are gitignored (.gitignore:26 "build/").

PRESET ?= portable-gcc
JOBS ?= 8
# WIN_PRESET picks the config for the d3d11 target; WIN_FLAGS passes extra
# configure flags (CI skips the restore and version steps it runs itself).
WIN_PRESET ?= windows-release
WIN_FLAGS ?=

.PHONY: all configure test layers sanitize clean windows-debug windows-release windows-zip-release windows-zip-release-injector d3d11 zip-release

all:
	cmake --preset $(PRESET) -DXXMI_SANITIZERS=OFF
	cmake --build --preset $(PRESET) --parallel $(JOBS)

configure:
	cmake --preset $(PRESET) -DXXMI_SANITIZERS=OFF

test:
	cmake --preset $(PRESET)
	cmake --build --preset $(PRESET) --parallel $(JOBS)
	ctest --preset $(PRESET)

layers:
	python3 -B tools/check-layers.py
	python3 -B tools/test_check_layers.py

sanitize: test

clean:
	rm -rf build

windows-debug:
	cmake --preset windows-debug
	cmake --build --preset windows-debug

windows-release:
	cmake --preset windows-release
	cmake --build --preset windows-release

windows-zip-release:
	cmake --preset windows-zip-release
	cmake --build --preset windows-zip-release

windows-zip-release-injector:
	cmake --preset windows-zip-release-injector
	cmake --build --preset windows-zip-release-injector

d3d11:
	cmake --preset $(WIN_PRESET) $(WIN_FLAGS)
	cmake --build --preset $(WIN_PRESET) --target xxmi_d3d11

# Everything the release zip ships: d3d11.dll (MSVC) and 3dmloader.dll (ClangCL).
zip-release:
	$(MAKE) d3d11 WIN_PRESET=windows-zip-release
	$(MAKE) windows-zip-release-injector
