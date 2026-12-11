# Thin wrapper around the CMake presets for the portable layers (Core, Script,
# Graphics/Common, Vulkan skeleton, DX12 script backend) and their CTest
# suite. CI runs the same presets (.github/workflows/build.yml), so a local
# build is the CI build. The windows-* presets build the DLLs and only work
# on a Windows host.
#
# Build dirs build/<preset> are gitignored (.gitignore:26 "build/").

PRESET ?= portable-gcc
JOBS ?= 8

.PHONY: all configure test sanitize clean windows-debug windows-release windows-zip-release

all:
	cmake --preset $(PRESET) -DXXMI_SANITIZERS=OFF
	cmake --build --preset $(PRESET) --parallel $(JOBS)

configure:
	cmake --preset $(PRESET) -DXXMI_SANITIZERS=OFF

test:
	cmake --preset $(PRESET)
	cmake --build --preset $(PRESET) --parallel $(JOBS)
	ctest --preset $(PRESET)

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
