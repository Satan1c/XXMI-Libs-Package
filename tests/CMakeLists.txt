# Portable regression tests: one CTest test per standalone pass/fail binary.
# Link sets copied verbatim from docs/ini-language-extensions/runtime-architecture.md
# (the doc gate), plus the 6 standalone Core test binaries that live outside
# the gate. The doc gate's raw clang++ commands remain the ground truth; this
# file automates the same proof.
#
# Includes come from xxmi_portable (repo root, replicating the gate's -I.).
# Sanitizer flags ride the global compile options set in the root file.

# Test compile parity with the doc gate: same warning set, sanitizers ride
# the compile flags (already global above via add_compile_options).
add_library(xxmi_test_setup INTERFACE)
target_compile_options(xxmi_test_setup INTERFACE -Wall -Wextra -Werror -g)

function(xxmi_add_test name)
    cmake_parse_arguments(TEST "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${TEST_SOURCES})
    target_link_libraries(${name} PRIVATE xxmi_portable xxmi_test_setup ${TEST_LIBS})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

# Doc-gate binary: full script runtime + DX12 script backend.
# xxmi_d3d12_portable propagates xxmi_script and xxmi_graphics_common
# (PUBLIC), so listing all three duplicates libs on the link line.
xxmi_add_test(ScriptRuntimeTests
    SOURCES ${CMAKE_SOURCE_DIR}/Script/tests/ScriptRuntimeTests.cpp
    LIBS xxmi_d3d12_portable)

# Combined Core utilities gate (CoreTests.cpp covers Hash, FlatHashMap,
# EnumName, ShaderRegexText, IniParam, PoolIndex).
xxmi_add_test(CoreTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CoreTests.cpp
    LIBS xxmi_core)

# Command-family gate binaries; link sets copied verbatim from
# docs/ini-language-extensions/runtime-architecture.md.
xxmi_add_test(t1_FlowCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FlowCommandsTests.cpp)
xxmi_add_test(t2_RunCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/RunCommandsTests.cpp ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptProgram.cpp
            ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptRuntime.cpp)
xxmi_add_test(t3_IfCommand
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/IfCommandTests.cpp ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptProgram.cpp
            ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptRuntime.cpp ${CMAKE_SOURCE_DIR}/Script/Commands/FlowControl.cpp
            ${CMAKE_SOURCE_DIR}/Script/Variables/ScriptVariable.cpp ${CMAKE_SOURCE_DIR}/Script/Variables/VariableStorage.cpp)
xxmi_add_test(t4_CopyCommandList
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CopyCommandListTests.cpp ${CMAKE_SOURCE_DIR}/Core/Commands/CopyCommandList.cpp
            ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptProgram.cpp ${CMAKE_SOURCE_DIR}/Script/Runtime/ScriptRuntime.cpp
            ${CMAKE_SOURCE_DIR}/Script/Commands/FlowControl.cpp ${CMAKE_SOURCE_DIR}/Script/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Script/Variables/VariableStorage.cpp)
xxmi_add_test(t5_AssignmentCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/AssignmentCommandsTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Variables/ScriptVariable.cpp)
xxmi_add_test(t6_PoolVariableOperation
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolVariableOperationTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Variables/ScriptVariable.cpp)
xxmi_add_test(t7_PoolCopyOperation
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolCopyOperationTests.cpp)
xxmi_add_test(t8_PoolRangeCopy
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolRangeCopyTests.cpp)
xxmi_add_test(t9_ResetPerFrameLimits
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ResetPerFrameLimitsTests.cpp)
xxmi_add_test(t10_FilterCopy
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FilterCopyTests.cpp)
xxmi_add_test(t11_ConditionalSlotCopy
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ConditionalSlotCopyTests.cpp)

# Standalone Core test binaries (outside the doc gate, same flags).
xxmi_add_test(HashTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/HashTests.cpp
    LIBS xxmi_core)
xxmi_add_test(EnumNameTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/EnumNameTests.cpp)
xxmi_add_test(IniParamTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/IniParamTests.cpp)
xxmi_add_test(FlatHashMapTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FlatHashMapTests.cpp)
xxmi_add_test(ShaderRegexTextTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderRegexTextTests.cpp)
xxmi_add_test(PoolIndexTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolIndexTests.cpp
    LIBS xxmi_core)