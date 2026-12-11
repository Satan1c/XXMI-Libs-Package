# Thin wrapper around CMake for the portable layers (Core, Script,
# Graphics/Common, Vulkan skeleton, DX12 script backend) and their CTest
# suite. Mirrors tools/build.ps1's role for the MSBuild path; the two
# systems share no state.
#
# Build dir build/portable is gitignored (.gitignore:26 "build/").

BUILD_DIR ?= build/portable
JOBS ?= 8

.PHONY: all configure test sanitize clean

all:
	cmake -S . -B $(BUILD_DIR) -DXXMI_BUILD_TESTS=ON -DXXMI_SANITIZERS=OFF
	cmake --build $(BUILD_DIR) -j $(JOBS)

configure:
	cmake -S . -B $(BUILD_DIR) -DXXMI_BUILD_TESTS=ON -DXXMI_SANITIZERS=OFF

test:
	cmake -S . -B $(BUILD_DIR) -DXXMI_BUILD_TESTS=ON -DXXMI_SANITIZERS=ON
	cmake --build $(BUILD_DIR) -j $(JOBS)
	ctest --test-dir $(BUILD_DIR) --output-on-failure

sanitize: test

clean:
	rm -rf $(BUILD_DIR)
