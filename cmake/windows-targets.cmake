# Windows-native mirrors of Platform/Windows/XXMI.vcxproj (d3d11),
# Platform/Windows/DX12/XXMID3D12.vcxproj (d3d12) and
# InjectorLib/InjectorLib.vcxproj (3dmloader). This file DUPLICATES the vcxproj
# definitions on purpose, so CMake is the build path in CI while the .sln stays
# a manual fallback. When a TU or flag changes in a vcxproj, change it here in
# the same commit: nothing detects drift between the two.
#
# Included from the root CMakeLists.txt inside if(WIN32), after project().
# Requires: XXMI_SKIP_DEPS_RESTORE / XXMI_SKIP_VERSION_GEN options (root),
# CMAKE_CONFIGURATION_TYPES="Debug;Release;Zip Release" (presets).
#
# Config-name genex rule: "Zip Release" contains a space; the
# $<CONFIG:Zip Release> form FAILS to parse (verified). Use exactly:
#   DEBUGISH  -> $<CONFIG:Debug>
#   RELEASEISH-> $<OR:$<CONFIG:Release>,$<STREQUAL:$<CONFIG>,Zip Release>>
#   ZIPISH    -> $<STREQUAL:$<CONFIG>,Zip Release>

option(XXMI_SKIP_DEPS_RESTORE "Skip the pinned dependency restore custom command" OFF)
option(XXMI_SKIP_VERSION_GEN  "Skip the version header generation custom command" OFF)

# CMake before 4.0 ignores MSVC_RUNTIME_CHECKS and keeps /RTC1 in the Debug
# flags; the vcxproj has no runtime checks, so strip it there.
string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

# Output root for the mirrored DLLs. Defaults to <repo>/x64 so developer
# builds land exactly where the vcxproj puts them (F9; zip-release.yml and
# docs depend on it); override it to keep a CMake build apart from MSBuild's.
set(XXMI_OUTPUT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/x64"
    CACHE PATH "Root for mirrored DLL output (x64/<Config>[...])")

# Config classes (E1: never write $<CONFIG:Zip Release> — parse failure).
set(XXMI_DEBUGISH   "$<CONFIG:Debug>")
set(XXMI_RELEASEISH "$<OR:$<CONFIG:Release>,$<STREQUAL:$<CONFIG>,Zip Release>>")
set(XXMI_ZIPISH     "$<STREQUAL:$<CONFIG>,Zip Release>")

# Preprocessor definitions (vcxproj PreprocessorDefinitions, all configs).
# UNICODE/_UNICODE come from <CharacterSet>Unicode</CharacterSet> in the
# vcxproj (MSBuild adds -DUNICODE -D_UNICODE to the cl command line outside
# PreprocessorDefinitions); CMake has no CharacterSet equivalent, so they
# must be listed here or every Win32 call binds to its *A variant.
set(XXMI_BASE_DEFINES
  UNICODE
  _UNICODE
  NOMINMAX
  CRC32C_STATIC=1
  PCRE2_STATIC
  PCRE2_CODE_UNIT_WIDTH=8
  _CRT_SECURE_CPP_OVERLOAD_STANDARD_NAMES=1
  _CRT_SECURE_CPP_OVERLOAD_STANDARD_NAMES_COUNT=1
  _WINDOWS
  _USRDLL
  RESHADE_VERBOSE_LOG=1)

set(XXMI_DEBUG_DEFINES   _DEBUG_LAYER=1)
set(XXMI_RELEASE_DEFINES NDEBUG)

# Include dirs: vcxproj AdditionalIncludeDirectories (repo-relative,
# CMake joins to absolute). $(SolutionDir) == repo root. Order mirrors the
# vcxproj; duplicate entries in the vcxproj are collapsed (no semantic
# effect on include resolution). BinaryDecompiler dirs come from the
# vcxproj IncludePath property (F10) and are listed here explicitly.
set(XXMI_INCLUDE_DIRS
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/HLSLDecompiler"
  "${CMAKE_CURRENT_SOURCE_DIR}/D3D_Shaders"
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler"
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/d3d12/include/directx"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/d3d911on12/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg-installed/x64-windows-static/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg-installed/x64-windows-static/include/directxtk"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/WindowsSDK"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/CRC32C"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/utfcpp/source"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/res"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/source"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/source/d3d11"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/source/d3d12"
  "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyLibs/ReShade/source/dxgi")

# Link libraries (F7). Debug swaps minhook/pcre2 debug names; the other
# seven libs are identical in all configs. Split into common vs per-config
# so each target_link_libraries item is a single scalar inside a genex (E9).
set(XXMI_LINK_LIBS_COMMON
  DirectXTex.lib DirectXTK.lib XINPUT9_1_0.lib
  d3dcompiler.lib DXGI.lib Shlwapi.lib Dbghelp.lib)
set(XXMI_LINK_LIBS_RELEASE_ONLY minhook.x64.lib pcre2-8.lib)
set(XXMI_LINK_LIBS_DEBUG_ONLY   minhook.x64d.lib pcre2-8d.lib)
# d3d12.lib is NEVER linked (F8).

# MaxSpeed, IntrinsicFunctions and WholeProgramOptimization for Release and
# Zip Release (D3/E6). The genex in INTERPROCEDURAL_OPTIMIZATION is never
# evaluated, so IPO is set through explicit /GL and /LTCG instead. Static
# libraries get only /GL: the consuming DLL does the LTCG link.
function(xxmi_apply_release_optimisation TARGET_NAME)
  target_compile_options(${TARGET_NAME} PRIVATE
    "$<${XXMI_RELEASEISH}:/O2>"
    "$<${XXMI_RELEASEISH}:/Oi>"
    "$<${XXMI_RELEASEISH}:/GL>")

  get_target_property(_target_type ${TARGET_NAME} TYPE)
  if(NOT _target_type STREQUAL "STATIC_LIBRARY")
    target_link_options(${TARGET_NAME} PRIVATE
      "$<${XXMI_RELEASEISH}:/LTCG:INCREMENTAL>")
  endif()
endfunction()

function(xxmi_add_windows_dll)
  cmake_parse_arguments(ARG "" "TARGET_NAME;OUTPUT_NAME;DEF_FILE"
                        "SOURCES;STDCPP17_SOURCES;OUTPUT_SUBDIR" ${ARGN})

  add_library(${ARG_TARGET_NAME} SHARED ${ARG_SOURCES})

  target_include_directories(${ARG_TARGET_NAME} PRIVATE ${XXMI_INCLUDE_DIRS})

  target_compile_definitions(${ARG_TARGET_NAME} PRIVATE ${XXMI_BASE_DEFINES})
  target_compile_definitions(${ARG_TARGET_NAME} PRIVATE
    "$<${XXMI_DEBUGISH}:${XXMI_DEBUG_DEFINES}>"
    "$<${XXMI_RELEASEISH}:${XXMI_RELEASE_DEFINES}>")

  # Language: project-wide stdcpp20 comes from root CMAKE_CXX_STANDARD 20;
  # the 35 override TUs get /std:c++17 as per-source COMPILE_OPTIONS, which
  # land after the target-level <LanguageStandard> flag on the cl command
  # line (MSVC: last /std wins). E10: verified on Makefile generator locally.
  # Paths are repo-relative and identical to the entries in ARG_SOURCES, so
  # CMake maps them to the same source files (the function runs in the root
  # directory scope; relative paths resolve against it on both calls).
  foreach(_std17_file IN LISTS ARG_STDCPP17_SOURCES)
    set_source_files_properties("${_std17_file}" PROPERTIES
      COMPILE_OPTIONS "/std:c++17")
  endforeach()

  # Per-config flags (D1/D5; E5 flag mapping). CMAKE_CXX_FLAGS_<CONFIG> for
  # "Zip Release" is empty by default (E2), so everything is explicit here.
  target_compile_options(${ARG_TARGET_NAME} PRIVATE
    "/W3"
    # vcxproj ExceptionHandling=Async maps to /EHa, not /EHsc: the
    # decompiler's catch(...) in DecompileHLSL.cpp is documented to depend
    # on catching system-level exceptions (access violations inside
    # ParseCode/DecodeDXBC), which only /EHa enables. /EHsc would drop the
    # crash guard in CMake-built binaries.
    "/EHa"
    "$<${XXMI_DEBUGISH}:/Od>"
    "$<${XXMI_DEBUGISH}:/Zi>"
    "$<${XXMI_DEBUGISH}:/GS>"
    "$<${XXMI_RELEASEISH}:/Ot>"
    "$<${XXMI_RELEASEISH}:/Gy>"
    "$<${XXMI_RELEASEISH}:/GS->"
    "$<${XXMI_RELEASEISH}:/MP>")

  xxmi_apply_release_optimisation(${ARG_TARGET_NAME})

  # Static CRT, matching RuntimeLibrary exactly (D7/E3).
  set_target_properties(${ARG_TARGET_NAME} PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

  # No runtime checks in any config (vcxproj has no BasicRuntimeChecks;
  # CMake would otherwise add /RTCs /RTCu in Debug) (E4). The property
  # needs CMake 4.0; older versions are handled at the top of this file.
  set_target_properties(${ARG_TARGET_NAME} PROPERTIES
    MSVC_RUNTIME_CHECKS "")

  # Link: def file, forced symbol, subsystem, incremental/optimize flags
  # (D16-D19; F6).
  target_link_options(${ARG_TARGET_NAME} PRIVATE
    "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/${ARG_DEF_FILE}"
    "/INCLUDE:CreateDXGIFactory"
    "/SUBSYSTEM:WINDOWS")
  # LinkIncremental=false all configs (F6); OptimizeReferences=true +
  # EnableCOMDATFolding=false only Release/ZipRelease (F6/D16);
  # GenerateDebugInformation true Debug+Release, false ZipRelease ->
  # /DEBUG vs /DEBUG:NONE (F6, E5).
  target_link_options(${ARG_TARGET_NAME} PRIVATE
    "/INCREMENTAL:NO"
    "$<${XXMI_RELEASEISH}:/OPT:REF>"
    "$<${XXMI_RELEASEISH}:/OPT:NOICF>"
    "$<${XXMI_ZIPISH}:/DEBUG:NONE>"
    "$<$<NOT:${XXMI_ZIPISH}>:/DEBUG>")

  target_link_directories(${ARG_TARGET_NAME} PRIVATE
    "$<${XXMI_DEBUGISH}:${CMAKE_CURRENT_SOURCE_DIR}/vcpkg-installed/x64-windows-static/debug/lib>"
    "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg-installed/x64-windows-static/lib")
  # Per-library genex items (E9 verified scalar quoted items; list-valued
  # genex items are avoided on purpose - a ";" inside $<...> can be split
  # by the generator before genex evaluation). Common libs in all configs;
  # minhook/pcre2 swap debug names in Debug.
  foreach(_lib IN LISTS XXMI_LINK_LIBS_COMMON)
    target_link_libraries(${ARG_TARGET_NAME} PRIVATE "${_lib}")
  endforeach()
  foreach(_lib IN LISTS XXMI_LINK_LIBS_RELEASE_ONLY)
    target_link_libraries(${ARG_TARGET_NAME} PRIVATE "$<${XXMI_RELEASEISH}:${_lib}>")
  endforeach()
  foreach(_lib IN LISTS XXMI_LINK_LIBS_DEBUG_ONLY)
    target_link_libraries(${ARG_TARGET_NAME} PRIVATE "$<${XXMI_DEBUGISH}:${_lib}>")
  endforeach()

  # Outputs (D12/F9): x64/<Config>[OUTPUT_SUBDIR], TargetName mirror.
  # (ARG_OUTPUT_SUBDIR is "/d3d12" for d3d12, unset for d3d11.)
  set_target_properties(${ARG_TARGET_NAME} PROPERTIES
    OUTPUT_NAME "${ARG_OUTPUT_NAME}"
    RUNTIME_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>${ARG_OUTPUT_SUBDIR}"
    LIBRARY_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>${ARG_OUTPUT_SUBDIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>${ARG_OUTPUT_SUBDIR}")

  # PRE_BUILD mirrors of the vcxproj MSBuild targets (D9/E11).
  if(NOT XXMI_SKIP_DEPS_RESTORE)
    add_custom_command(TARGET ${ARG_TARGET_NAME} PRE_BUILD
      COMMAND powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass
              -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/restore-deps.ps1"
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      VERBATIM)
  endif()
  if(NOT XXMI_SKIP_VERSION_GEN)
    add_custom_command(TARGET ${ARG_TARGET_NAME} PRE_BUILD
      COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
              -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate-version.ps1"
              -VersionFile "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/Common/version.h"
              -OutputFile "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/Common/version.generated.h"
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      VERBATIM)
  endif()

  # POST_BUILD mirror of the xcopy event (F4): Dependencies/*.* to target dir.
  add_custom_command(TARGET ${ARG_TARGET_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies"
            "$<TARGET_FILE_DIR:${ARG_TARGET_NAME}>"
    VERBATIM)
endfunction()

set(XXMI_D3D11_SOURCES
  "D3D_Shaders/Assembler.cpp"  "D3D_Shaders/SignatureParser.cpp"  "HLSLDecompiler/DecompileHLSL.cpp"
  "ThirdPartyLibs/CRC32C/crc32c.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11on12_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device_context.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_extensions.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_resource.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_descriptor_heap.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device_extensions.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list_immediate.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_swapchain.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pipeline_library.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pix.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_resource.cpp"  "ThirdPartyLibs/ReShade/source/dll_log.cpp"  "ThirdPartyLibs/ReShade/source/dll_main.cpp"
  "ThirdPartyLibs/ReShade/source/dll_resources.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_adapter.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_device.cpp"
  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_factory.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_swapchain.cpp"  "ThirdPartyLibs/ReShade/source/hook.cpp"
  "ThirdPartyLibs/ReShade/source/hook_manager.cpp"  "ThirdPartyLibs/ReShade/source/runtime.cpp"  "Graphics/DirectX11/Shaders/ByteCodeReader.cpp"
  "Graphics/DirectX11/Commands/CommandList.cpp"  "Graphics/DirectX11/Commands/D3D11Expressions.cpp"  "Graphics/DirectX11/Commands/D3D11Operands.cpp"  "Graphics/DirectX11/iid.cpp"
  "Graphics/DirectX11/util.cpp"  "Platform/Windows/cursor.cpp"  "Graphics/DirectX11/d3d11.cpp"
  "Graphics/DirectX11/d3d11on12.cpp"  "Graphics/DirectX12/D3D12Device.cpp"  "Graphics/DirectX11/Resources/DHash64Gpu.cpp"
  "Platform/Windows/DllMain.cpp"  "Platform/Windows/DllMainCommon.cpp"  "Graphics/DXGI/dxgi.cpp"  "Graphics/DirectX11/Diagnostics/FrameAnalysis.cpp"
  "Graphics/DirectX11/D3D11Context.cpp"  "Graphics/DirectX11/D3D11Device.cpp"  "Graphics/DirectX11/D3D11SwapChain.cpp"
  "Graphics/Common/GraphicsBackend.cpp"  "Graphics/DirectX11/Resources/D3D11InputLayout.cpp"  "Platform/Windows/IniFile.cpp"
  "Platform/Windows/ReShadeRuntime.cpp"  "Platform/Windows/ReShadeRuntimeCommon.cpp"  "Graphics/DirectX11/Diagnostics/Hunting.cpp"  "Graphics/DirectX11/IniHandler.cpp"
  "Platform/Windows/input.cpp"  "Platform/Windows/lock.cpp"  "Graphics/DirectX11/Diagnostics/Overlay.cpp"
  "Graphics/DirectX11/Commands/Override.cpp"  "Graphics/DirectX11/Diagnostics/profiling.cpp"  "Graphics/DirectX11/Resources/SlotCache.cpp"
  "Graphics/DirectX11/Commands/BindHazards.cpp"  "Graphics/DirectX11/Resources/ResourceHash.cpp"  "Graphics/DirectX11/Shaders/ShaderRegex.cpp"
  "Script/Commands/CommandRegistry.cpp"  "Core/Runtime/FlowControl.cpp"  "Script/Expressions/ExpressionParser.cpp"  "Script/Expressions/ExpressionLexer.cpp"  "Script/Expressions/ExpressionGrammar.cpp"
  "Script/Ini/IniDocument.cpp"  "Script/Ini/IniParser.cpp"  "Core/Runtime/ScriptProgram.cpp"
  "Core/Runtime/ScriptRuntime.cpp"  "Core/Variables/ScriptVariable.cpp"  "Core/Variables/VariableStorage.cpp"  "Core/Expressions/ExpressionNode.cpp"  "Core/Expressions/OperandNode.cpp"  "Core/Expressions/OperandRegistry.cpp"  "Core/Expressions/CoreOperands.cpp"  "Core/Expressions/Operators.cpp"  "Core/Expressions/OperatorDefinitions.cpp"
  "Graphics/DirectX11/D3D11ScriptBackend.cpp"  "Graphics/DirectX12/D3D12CommandQueue.cpp"
  "Graphics/DirectX11/Commands/D3D11DrawHooks.cpp"  "Graphics/DirectX11/Commands/D3D11ScriptResources.cpp"
  "Graphics/DirectX11/Diagnostics/D3D11ContextHunting.cpp"  "Graphics/DirectX11/Resources/D3D11ContextResources.cpp"  "Graphics/DirectX11/Resources/D3D11CustomResource.cpp"
  "Graphics/DirectX11/Resources/D3D11CustomResourcePool.cpp"  "Graphics/DirectX11/Resources/D3D11InputLayoutCache.cpp"  "Graphics/DirectX11/Resources/D3D11ResourceCreation.cpp"
  "Graphics/DirectX11/Shaders/D3D11CustomShader.cpp"  "Graphics/DirectX11/Shaders/D3D11ShaderBindings.cpp"  "Graphics/DirectX11/Shaders/D3D11ShaderOverrides.cpp"
  "Graphics/DirectX11/Shaders/D3D11ShaderReplacement.cpp"  "Script/Ini/IniProgram.cpp"  "Script/Host/IniHost.cpp"
  "Core/Hash.cpp"  "Core/PoolIndex.cpp"  "Core/Commands/CopyCommandList.cpp"
  "Core/BindHazardBarrier.cpp"  "Core/InputLayoutHash.cpp"  "Core/DrawRegionMath.cpp"
  "Core/FuzzyMatch.cpp"
)

set(XXMI_D3D12_SOURCES
  "D3D_Shaders/Assembler.cpp"  "D3D_Shaders/SignatureParser.cpp"  "HLSLDecompiler/DecompileHLSL.cpp"
  "ThirdPartyLibs/CRC32C/crc32c.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11on12_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device_context.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_extensions.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_resource.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_descriptor_heap.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device_extensions.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list_immediate.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_swapchain.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pipeline_library.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pix.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_resource.cpp"  "ThirdPartyLibs/ReShade/source/dll_log.cpp"  "ThirdPartyLibs/ReShade/source/dll_main.cpp"
  "ThirdPartyLibs/ReShade/source/dll_resources.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_adapter.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_device.cpp"
  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_factory.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_swapchain.cpp"  "ThirdPartyLibs/ReShade/source/hook.cpp"
  "ThirdPartyLibs/ReShade/source/hook_manager.cpp"  "ThirdPartyLibs/ReShade/source/runtime.cpp"  "Graphics/DirectX11/Shaders/ByteCodeReader.cpp"
  "Graphics/DirectX11/Commands/CommandList.cpp"  "Graphics/DirectX11/Commands/D3D11Expressions.cpp"  "Graphics/DirectX11/Commands/D3D11Operands.cpp"  "Graphics/DirectX11/iid.cpp"
  "Graphics/DirectX11/util.cpp"  "Platform/Windows/cursor.cpp"  "Graphics/DirectX11/d3d11.cpp"
  "Graphics/DirectX11/d3d11on12.cpp"  "Graphics/DirectX12/D3D12Device.cpp"  "Graphics/DirectX11/Resources/DHash64Gpu.cpp"
  "Platform/Windows/DX12/DllMain12.cpp"  "Platform/Windows/DllMainCommon.cpp"  "Graphics/DXGI/dxgi.cpp"  "Graphics/DirectX11/Diagnostics/FrameAnalysis.cpp"
  "Graphics/DirectX11/D3D11Context.cpp"  "Graphics/DirectX11/D3D11Device.cpp"  "Graphics/DirectX11/D3D11SwapChain.cpp"
  "Graphics/Common/GraphicsBackend.cpp"  "Graphics/DirectX11/Resources/D3D11InputLayout.cpp"  "Platform/Windows/IniFile.cpp"
  "Platform/Windows/DX12/ReShadeRuntime12.cpp"  "Platform/Windows/ReShadeRuntimeCommon.cpp"  "Graphics/DirectX11/Diagnostics/Hunting.cpp"  "Graphics/DirectX11/IniHandler.cpp"
  "Platform/Windows/input.cpp"  "Platform/Windows/lock.cpp"  "Graphics/DirectX11/Diagnostics/Overlay.cpp"
  "Graphics/DirectX11/Commands/Override.cpp"  "Graphics/DirectX11/Diagnostics/profiling.cpp"  "Graphics/DirectX11/Resources/SlotCache.cpp"
  "Graphics/DirectX11/Commands/BindHazards.cpp"  "Graphics/DirectX11/Resources/ResourceHash.cpp"  "Graphics/DirectX11/Shaders/ShaderRegex.cpp"
  "Script/Commands/CommandRegistry.cpp"  "Core/Runtime/FlowControl.cpp"  "Script/Expressions/ExpressionParser.cpp"  "Script/Expressions/ExpressionLexer.cpp"  "Script/Expressions/ExpressionGrammar.cpp"
  "Script/Ini/IniDocument.cpp"  "Script/Ini/IniParser.cpp"  "Core/Runtime/ScriptProgram.cpp"
  "Core/Runtime/ScriptRuntime.cpp"  "Core/Variables/ScriptVariable.cpp"  "Core/Variables/VariableStorage.cpp"  "Core/Expressions/ExpressionNode.cpp"  "Core/Expressions/OperandNode.cpp"  "Core/Expressions/OperandRegistry.cpp"  "Core/Expressions/CoreOperands.cpp"  "Core/Expressions/Operators.cpp"  "Core/Expressions/OperatorDefinitions.cpp"
  "Graphics/DirectX11/D3D11ScriptBackend.cpp"  "Graphics/DirectX12/D3D12CommandQueue.cpp"  "Graphics/DirectX12/D3D12ScriptBackend.cpp"
  "Graphics/DirectX11/Commands/D3D11DrawHooks.cpp"  "Graphics/DirectX11/Commands/D3D11ScriptResources.cpp"
  "Graphics/DirectX11/Diagnostics/D3D11ContextHunting.cpp"  "Graphics/DirectX11/Resources/D3D11ContextResources.cpp"  "Graphics/DirectX11/Resources/D3D11CustomResource.cpp"
  "Graphics/DirectX11/Resources/D3D11CustomResourcePool.cpp"  "Graphics/DirectX11/Resources/D3D11InputLayoutCache.cpp"  "Graphics/DirectX11/Resources/D3D11ResourceCreation.cpp"
  "Graphics/DirectX11/Shaders/D3D11CustomShader.cpp"  "Graphics/DirectX11/Shaders/D3D11ShaderBindings.cpp"  "Graphics/DirectX11/Shaders/D3D11ShaderOverrides.cpp"
  "Graphics/DirectX11/Shaders/D3D11ShaderReplacement.cpp"  "Script/Ini/IniProgram.cpp"  "Script/Host/IniHost.cpp"
  "Core/Hash.cpp"  "Core/PoolIndex.cpp"  "Core/Commands/CopyCommandList.cpp"
  "Core/FuzzyMatch.cpp"
)

set(XXMI_STDCPP17_SOURCES
  "ThirdPartyLibs/CRC32C/crc32c.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11on12_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_device_context.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_extensions.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d11/d3d11_resource.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_list.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_descriptor_heap.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_device_extensions.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_list_immediate.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_command_queue.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_device.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_swapchain.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_impl_type_convert.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pipeline_library.cpp"  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_pix.cpp"
  "ThirdPartyLibs/ReShade/source/d3d12/d3d12_resource.cpp"  "ThirdPartyLibs/ReShade/source/dll_log.cpp"  "ThirdPartyLibs/ReShade/source/dll_main.cpp"
  "ThirdPartyLibs/ReShade/source/dll_resources.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_adapter.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_device.cpp"
  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_factory.cpp"  "ThirdPartyLibs/ReShade/source/dxgi/dxgi_swapchain.cpp"  "ThirdPartyLibs/ReShade/source/hook.cpp"
  "ThirdPartyLibs/ReShade/source/hook_manager.cpp"  "ThirdPartyLibs/ReShade/source/runtime.cpp"
)

# BinaryDecompiler static library (mirrors BinaryDecompiler/BinaryDecompiler.vcxproj,
# a ProjectReference of BOTH dll vcxprojs). The vcxproj sets CharacterSet
# Unicode, so UNICODE/_UNICODE are defined even though the code makes no Win32
# calls. The dll targets link it via target_link_libraries below.
add_library(xxmi_binary_decompiler STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler/decode.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler/decodeDX9.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler/reflect.cpp")

target_include_directories(xxmi_binary_decompiler PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/BinaryDecompiler/include")

target_compile_options(xxmi_binary_decompiler PRIVATE "/W3" "/EHa") # BinaryDecompiler.vcxproj uses ExceptionHandling=Async
target_compile_definitions(xxmi_binary_decompiler PRIVATE
  UNICODE
  _UNICODE
  "$<${XXMI_RELEASEISH}:NDEBUG>")

# BufferSecurityCheck=false in the vcxproj Release and Zip Release configs;
# Debug keeps the CMake /GS default.
target_compile_options(xxmi_binary_decompiler PRIVATE
  "$<${XXMI_RELEASEISH}:/GS->")

# BinaryDecompiler.vcxproj sets no LanguageStandard, so MSBuild uses the v143
# default (C++14). The root project sets CMAKE_CXX_STANDARD 20, which this
# target would otherwise inherit; pin it to 14 so the object code matches the
# vcxproj build.
set_target_properties(xxmi_binary_decompiler PROPERTIES
  CXX_STANDARD 14
  CXX_STANDARD_REQUIRED ON)

set_target_properties(xxmi_binary_decompiler PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

xxmi_apply_release_optimisation(xxmi_binary_decompiler)

xxmi_add_windows_dll(
  TARGET_NAME xxmi_d3d11
  OUTPUT_NAME d3d11
  DEF_FILE Platform/Windows/exports.def
  SOURCES ${XXMI_D3D11_SOURCES}
  STDCPP17_SOURCES ${XXMI_STDCPP17_SOURCES})

target_link_libraries(xxmi_d3d11 PRIVATE xxmi_binary_decompiler)

xxmi_add_windows_dll(
  TARGET_NAME xxmi_d3d12
  OUTPUT_NAME d3d12
  DEF_FILE Platform/Windows/DX12/exports_d3d12.def
  OUTPUT_SUBDIR "/d3d12"
  SOURCES ${XXMI_D3D12_SOURCES}
  STDCPP17_SOURCES ${XXMI_STDCPP17_SOURCES})

target_link_libraries(xxmi_d3d12 PRIVATE xxmi_binary_decompiler)

# 3dmloader.dll, mirroring InjectorLib/InjectorLib.vcxproj. The vcxproj uses
# the ClangCL toolset in Zip Release only; the VS generator fixes the toolset
# per configure and VS_PLATFORM_TOOLSET cannot switch compilers per target, so
# the windows-zip-release-injector preset sets it and builds this target alone.
add_library(xxmi_3dmloader SHARED
  InjectorLib/Injector.cpp
  Injector/InjectionCheck.cpp)

if(NOT CMAKE_GENERATOR_TOOLSET STREQUAL "ClangCL")
  set_target_properties(xxmi_3dmloader PROPERTIES EXCLUDE_FROM_ALL ON)
endif()

target_include_directories(xxmi_3dmloader PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

# UNICODE/_UNICODE come from CharacterSet=Unicode, as for the DLL targets.
target_compile_definitions(xxmi_3dmloader PRIVATE
  UNICODE
  _UNICODE
  _CONSOLE
  "$<${XXMI_DEBUGISH}:_DEBUG>"
  "$<${XXMI_RELEASEISH}:NDEBUG>")

# The vcxproj sets no LanguageStandard: MSBuild uses the toolset default
# (C++14), and InjectionCheck.h is written to stay C++14-compatible.
set_target_properties(xxmi_3dmloader PROPERTIES
  CXX_STANDARD 14
  CXX_STANDARD_REQUIRED ON)

target_compile_options(xxmi_3dmloader PRIVATE
  "/W3"
  "/sdl"
  "$<${XXMI_DEBUGISH}:/Od>"
  "$<${XXMI_RELEASEISH}:/Gy>")

# No RuntimeLibrary in the vcxproj: MSBuild defaults to the DLL runtime,
# unlike the DLL targets above that pin the static one.
set_target_properties(xxmi_3dmloader PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
  MSVC_RUNTIME_CHECKS "")

xxmi_apply_release_optimisation(xxmi_3dmloader)

# SubSystem is Console even though this is a DLL; there is no .def file, the
# exports come from __declspec(dllexport). Debug keeps the default
# incremental link.
target_link_options(xxmi_3dmloader PRIVATE
  "/SUBSYSTEM:CONSOLE"
  "$<${XXMI_RELEASEISH}:/INCREMENTAL:NO>"
  "$<${XXMI_RELEASEISH}:/OPT:REF>"
  "$<${XXMI_RELEASEISH}:/OPT:ICF>"
  "$<${XXMI_ZIPISH}:/DEBUG:NONE>"
  "$<$<NOT:${XXMI_ZIPISH}>:/DEBUG>")
target_link_libraries(xxmi_3dmloader PRIVATE version.lib)

set_target_properties(xxmi_3dmloader PROPERTIES
  OUTPUT_NAME 3dmloader
  RUNTIME_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>"
  LIBRARY_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>"
  ARCHIVE_OUTPUT_DIRECTORY "${XXMI_OUTPUT_ROOT}/$<CONFIG>")

# d3d11-only extras (F5): resource script. Added to the d3d11 target only.
target_sources(xxmi_d3d11 PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/Platform/Windows/DirectX11.rc")

# DirectX11.rc includes Graphics/Common/version.h which unconditionally
# #includes "version.generated.h" (Graphics/Common/, F12/D26). The header sits
# beside its includer, so rc.exe resolves it relative to the including file -
# no extra RC-specific flags needed. (If CI shows rc failing to find
# version.generated.h, add
# set_target_properties(xxmi_d3d11 PROPERTIES RC_INCLUDE_DIRECTORIES
# "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/Common") - recorded as a Risks
# contingency.)

# d3d11-only: version header generation (F5 - DX12 has no such target in
# the vcxproj, but Overlay.cpp/util.h compile into BOTH DLLs and include
# version.h -> version.generated.h (F12/D21), so d3d12 also needs the file
# to EXIST; the generate-version PRE_BUILD above therefore runs for both,
# matching the vcxproj only in the XXMI project. Deviation is intentional
# and recorded here: the DX12 vcxproj relies on the file already existing
# from a previous XXMI build; the CMake mirror generates it for both so a
# clean workspace builds either DLL standalone.
