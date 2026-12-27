cmake_minimum_required(VERSION 3.21...4.5)

project(xxmi LANGUAGES CXX)

# Portable build of the platform-free layers (Core, Script) plus their
# regression tests, and on Windows the DLL targets CI ships. The
# .sln/.vcxproj files stay as a manual fallback.
#
# Hard exclusions - these files are deliberately NOT part of any target
# below and must never be added by a glob:
#   - Injector/IniParserLite.cpp: uses _stricmp; Injector-only, no DllMain.
#   - Core/Logging/log.h: localtime_s/asctime_s + "using namespace std".
#   - Common/version.h and version.generated.h: Windows resource
#     shape; no portable TU includes them (only DirectX11 Diagnostics).
#   - IniConfig::ReadFile (Script/Ini/IniConfig.h): defined only in
#     Platform/Windows/Root/DllMain.cpp; no portable TU calls IniConfig::load,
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

# Sanitizers are a clang/gcc portable-path feature; MSVC rejects these
# flags outright. The Windows DLL mirror (below) never wants them.
if(XXMI_SANITIZERS AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# xxmi_portable: every portable target consumes headers via repo-root
# includes (replicates the doc gate's -I.). Public because the test
# executables (defined here) need it.
add_library(xxmi_portable INTERFACE)
target_include_directories(xxmi_portable INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(xxmi_portable INTERFACE cxx_std_20)

add_library(xxmi_core STATIC
  Core/Hash.cpp
  Core/PoolIndex.cpp
  Core/ShaderCacheFormat.cpp
  Core/ShaderIncludeList.cpp
  Core/Commands/ScriptCommands.cpp
  Core/BoundSlots.cpp
  Core/ResourceRegions.cpp
  Core/FuzzyMatch.cpp
  Core/Sound/ByteSource.cpp
  Core/Sound/Mp3SeekTable.cpp
  Core/Sound/Mp3Stream.cpp
  Core/Sound/PlayReader.cpp
  Core/Sound/SilentStart.cpp
  Core/Sound/Sound.cpp
  Core/FilterMatch.cpp
  Core/FilterPoolEntries.cpp
  Core/SlotMatch.cpp
  Core/Sound/SoundStream.cpp
  Core/Sound/StreamSession.cpp
  Core/Sound/StreamWorker.cpp
  Core/Sound/StreamedSound.cpp
  Core/Sound/WavAudio.cpp
  Core/Sound/WavChunks.cpp
  Core/Sound/WavHeader.cpp
  Core/Sound/WavLoopRegion.cpp
  Core/Sound/WavStream.cpp
  ThirdPartyLibs/dr_libs/dr_mp3.cpp
  Core/Input/InputActions.cpp
  Core/Overrides/Overrides.cpp
  Core/Hunting/HuntingActions.cpp
  Core/Threading/Threading.cpp)
find_package(Threads REQUIRED)
target_link_libraries(xxmi_core PUBLIC xxmi_portable Threads::Threads)

add_library(xxmi_script STATIC
  Core/Runtime/ScriptRuntime.cpp
  Core/Variables/Variables.cpp
  Core/Expressions/Expressions.cpp
  Core/Expressions/Operands.cpp
  Script/Commands/CommandRegistry.cpp
  Script/Commands/ArgumentReader.cpp
  Script/Commands/ExpressionParse.cpp
  Script/Commands/TargetParse.cpp
  Script/Commands/ParseEnvironment.cpp
  Script/Commands/ResourceParse.cpp
  Script/Commands/PoolParse.cpp
  Script/Commands/DrawParse.cpp
  Script/Commands/FlowParse.cpp
  Script/Commands/SoundParse.cpp
  Script/Commands/RunShaderParse.cpp
  Script/Ini/IniParser.cpp
  Script/Ini/IniIncludes.cpp
  Script/Ini/IniExpressions.cpp
  Script/Ini/IniSettings.cpp
  Script/Expressions/ExpressionParser.cpp
  Script/Expressions/ExpressionLexer.cpp
  Script/Expressions/ExpressionGrammar.cpp
  Script/Ini/IniDocument.cpp
  Script/Ini/ResourceDataParse.cpp
  Script/Ini/SectionParse.cpp
  Script/Ini/TextureOverrideParse.cpp
  Script/Host/IniHost.cpp)
target_link_libraries(xxmi_script PUBLIC xxmi_core)

if(XXMI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Windows-native DLL mirror (d3d11.dll / 3dmloader.dll).
#
# This branch duplicates the vcxproj definitions field-for-field on purpose
# (see cmake/windows-targets.cmake). The portable targets above are untouched
# by it; on Linux/macOS the file configures and builds exactly as before.
# ---------------------------------------------------------------------------
if(WIN32)
  # RC language for Platform/Windows/Root/DirectX11.rc (D24). enable_language
  # after project() is legal; policy defaults were already activated by
  # the project() call above, which is what CMP0091 (MSVC runtime library
  # abstraction) requires - the mirror targets set MSVC_RUNTIME_LIBRARY
  # explicitly and the presets pin CMAKE_MSVC_RUNTIME_LIBRARY as backup.
  enable_language(RC)

  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows-targets.cmake")
endif()
