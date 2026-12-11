cmake_minimum_required(VERSION 3.20)

project(xxmi LANGUAGES CXX)

# Portable build of the platform-free layers (Core, Script, Graphics/Common,
# the Vulkan and DX12 script backends) plus their regression tests. This is
# ADDITIVE to the MSBuild path, which stays canonical for the Windows DLLs.
#
# Hard exclusions - these files are deliberately NOT part of any target
# below and must never be added by a glob:
#   - Script/Ini/IniParserLite.cpp: uses _stricmp; Injector-only, no DllMain.
#   - Graphics/Common/log.h: localtime_s/asctime_s + "using namespace std".
#   - Graphics/Common/version.h and version.generated.h: Windows resource
#     shape; no portable TU includes them (only DirectX11 Diagnostics).
#   - IniConfig::ReadFile (Script/Ini/IniConfig.h): defined only in
#     Platform/Windows/IniFile.cpp; no portable TU calls IniConfig::load,
#     so the portable link set never references it.
#
# Explicit source lists only, never file(GLOB): a new portable TU must be
# added on purpose, and a Windows-only TU must fail loudly instead of being
# silently swept into the portable build.

option(XXMI_BUILD_TESTS "Build the portable regression test binaries" ON)
option(XXMI_SANITIZERS "Compile portable libraries and tests with ASan/UBSan" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(XXMI_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# xxmi_portable: every portable target consumes headers via repo-root
# includes (replicates the doc gate's -I.). Public because the test
# executables (defined here) and the Vulkan/DX12 interface targets need it.
add_library(xxmi_portable INTERFACE)
target_include_directories(xxmi_portable INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(xxmi_portable INTERFACE cxx_std_20)

add_library(xxmi_core STATIC
  Core/Hash.cpp
  Core/PoolIndex.cpp
  Core/Commands/CopyCommandList.cpp)
target_link_libraries(xxmi_core PUBLIC xxmi_portable)

add_library(xxmi_graphics_common STATIC
  Graphics/Common/GraphicsBackend.cpp)
target_link_libraries(xxmi_graphics_common PUBLIC xxmi_portable)

add_library(xxmi_script STATIC
  Script/Runtime/ScriptProgram.cpp
  Script/Runtime/ScriptRuntime.cpp
  Script/Variables/ScriptVariable.cpp
  Script/Variables/VariableStorage.cpp
  Script/Commands/CommandRegistry.cpp
  Script/Commands/FlowControl.cpp
  Script/Expressions/ExpressionParser.cpp
  Script/Ini/IniParser.cpp
  Script/Ini/IniDocument.cpp
  Script/Ini/IniProgram.cpp
  Script/Host/IniHost.cpp)
target_link_libraries(xxmi_script PUBLIC xxmi_core xxmi_graphics_common)

# Header-only Vulkan skeleton: references no Vk* types, so it compiles
# without the Vulkan SDK.
add_library(xxmi_vulkan INTERFACE)
target_link_libraries(xxmi_vulkan INTERFACE xxmi_script xxmi_graphics_common)
target_sources(xxmi_vulkan INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/Vulkan/VulkanScriptBackend.h")

add_library(xxmi_d3d12_portable STATIC
  Graphics/DirectX12/D3D12ScriptBackend.cpp
  Graphics/DirectX12/Commands/D3D12ScriptCommand.cpp)
target_link_libraries(xxmi_d3d12_portable PUBLIC xxmi_script xxmi_graphics_common)

if(XXMI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
