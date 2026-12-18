# Portable regression tests: one CTest test per standalone pass/fail binary.
# Link sets of the portable gate, plus the 6 standalone Core test binaries
# that live outside the gate.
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

# Doc-gate binary: full script runtime.
xxmi_add_test(ScriptRuntimeTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ScriptRuntimeTests.cpp
    LIBS xxmi_script)

# Combined Core utilities gate (CoreTests.cpp covers Hash, FlatHashMap,
# EnumName, ShaderRegexText, IniParam, PoolIndex).
xxmi_add_test(CoreTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CoreTests.cpp
    LIBS xxmi_core)

# Command-family gate binaries.
xxmi_add_test(t1_FlowCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FlowCommandsTests.cpp)
xxmi_add_test(t2_RunCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/RunCommandsTests.cpp ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptProgram.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptRuntime.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(t3_IfCommand
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/IfCommandTests.cpp ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptProgram.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptRuntime.cpp ${CMAKE_SOURCE_DIR}/Core/Runtime/FlowControl.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(t4_CopyCommandList
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CopyCommandListTests.cpp ${CMAKE_SOURCE_DIR}/Core/Commands/CopyCommandList.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptProgram.cpp ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptRuntime.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/FlowControl.cpp ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp)
xxmi_add_test(t5_AssignmentCommands
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/AssignmentCommandsTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(ScriptLogGateTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ScriptLogGateTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(InputActionTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/InputActionTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Input/InputAction.cpp
            ${CMAKE_SOURCE_DIR}/Core/Input/InputActions.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(OverrideTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/OverrideTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Overrides/Override.cpp
            ${CMAKE_SOURCE_DIR}/Core/Overrides/KeyOverride.cpp
            ${CMAKE_SOURCE_DIR}/Core/Overrides/PresetOverride.cpp
            ${CMAKE_SOURCE_DIR}/Core/Overrides/OverrideTransition.cpp
            ${CMAKE_SOURCE_DIR}/Core/Overrides/OverrideGlobalSave.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(HuntingTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/HuntingTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hunting/HuntingToggles.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hunting/TuneValues.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hunting/MarkingModeCycle.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hunting/HuntingBuffers.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(t6_PoolVariableOperation
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolVariableOperationTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp)
xxmi_add_test(t7_PoolCopyOperation
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolCopyOperationTests.cpp)
xxmi_add_test(t8_PoolRangeCopy
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolRangeCopyTests.cpp)
xxmi_add_test(t9_ResetPerFrameLimits
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ResetPerFrameLimitsTests.cpp)
xxmi_add_test(t10_FilterCopy
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FilterCopyTests.cpp)
xxmi_add_test(PoolVariableSnapshotTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolVariableSnapshotTests.cpp)

# Standalone Core test binaries (outside the doc gate, same flags).
xxmi_add_test(HashTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/HashTests.cpp
    LIBS xxmi_core)
xxmi_add_test(EnumNameTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/EnumNameTests.cpp)
xxmi_add_test(ResourceSpecTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ResourceSpecTests.cpp)
xxmi_add_test(IniParamTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/IniParamTests.cpp)
xxmi_add_test(FlatHashMapTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FlatHashMapTests.cpp)
xxmi_add_test(ShaderRegexTextTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderRegexTextTests.cpp)
xxmi_add_test(ShaderRegexOutcomeTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderRegexOutcomeTests.cpp)
xxmi_add_test(BlobStoreFormatTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/BlobStoreFormatTests.cpp)
xxmi_add_test(ShaderRegexCacheFormatTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderRegexCacheFormatTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/ShaderRegexCacheFormat.cpp)
xxmi_add_test(ShaderBytecodeRecordFormatTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderBytecodeRecordFormatTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/ShaderBytecodeRecordFormat.cpp)
xxmi_add_test(ShaderBytecodeValidationTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderBytecodeValidationTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/ShaderBytecodeValidation.cpp)
xxmi_add_test(ClipToLinesTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ClipToLinesTests.cpp)
xxmi_add_test(CoreStateTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CoreStateTests.cpp)
xxmi_add_test(RuntimeGlobalsTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/RuntimeGlobalsTests.cpp)
xxmi_add_test(OverrideDefaultsTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/OverrideDefaultsTests.cpp
    LIBS xxmi_script xxmi_core)
xxmi_add_test(PoolIndexTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolIndexTests.cpp
    LIBS xxmi_core)

# Batch 2: hostile + guard Script/Ini binaries (gate link sets verbatim).
xxmi_add_test(IniHostTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/IniHostTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Host/IniHost.cpp
            ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionParser.cpp
            ${CMAKE_SOURCE_DIR}/Script/Commands/CommandRegistry.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniDocument.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp)
xxmi_add_test(IniSettingsTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/IniSettingsTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniSettings.cpp
            ${CMAKE_SOURCE_DIR}/Script/Host/IniHost.cpp
            ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionParser.cpp
            ${CMAKE_SOURCE_DIR}/Script/Commands/CommandRegistry.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniDocument.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp)
xxmi_add_test(IniSectionValueTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/IniSectionValueTests.cpp
    LIBS xxmi_script)
xxmi_add_test(ResourceDataParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ResourceDataParseTests.cpp
    LIBS xxmi_script)
# Sources shared by the expression parser tests.
set(XXMI_EXPRESSION_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionParser.cpp
    ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionLexer.cpp
    ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionGrammar.cpp
    ${CMAKE_SOURCE_DIR}/Script/Expressions/IndexedIniParamText.cpp
    ${CMAKE_SOURCE_DIR}/Script/Expressions/IndexedIniParamParser.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/IndexedIniParam.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/ExpressionNode.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/OperandNode.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/OperandRegistry.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/CoreOperands.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/Operators.cpp
    ${CMAKE_SOURCE_DIR}/Core/Expressions/OperatorDefinitions.cpp
    ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
    ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp
    ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp)
xxmi_add_test(ExpressionGrammarTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ExpressionGrammarTests.cpp
            ${XXMI_EXPRESSION_TEST_SOURCES})
xxmi_add_test(CompoundAssignmentTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/CompoundAssignmentTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Expressions/CompoundAssignment.cpp
            ${XXMI_EXPRESSION_TEST_SOURCES})
xxmi_add_test(IndexedIniParamTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/IndexedIniParamTests.cpp
            ${XXMI_EXPRESSION_TEST_SOURCES})
xxmi_add_test(IniParserHostileTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/IniParserHostileTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniParser.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniSectionRules.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniIncludes.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/SectionNamespace.cpp
            ${CMAKE_SOURCE_DIR}/Script/Expressions/IndexedIniParamText.cpp
            ${CMAKE_SOURCE_DIR}/Script/Ini/IniDocument.cpp)
xxmi_add_test(FlowControlTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/FlowControlTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/FlowControl.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptProgram.cpp
            ${CMAKE_SOURCE_DIR}/Core/Runtime/ScriptRuntime.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp)
xxmi_add_test(VariableStorageTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/VariableStorageTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/ScriptVariable.cpp
            ${CMAKE_SOURCE_DIR}/Core/Variables/VariableStorage.cpp)
xxmi_add_test(ExpressionParserTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ExpressionParserTests.cpp
            ${CMAKE_SOURCE_DIR}/Script/Expressions/ExpressionParser.cpp
            ${CMAKE_SOURCE_DIR}/Script/Commands/CommandRegistry.cpp)

# Batch 3: quirk-pinning Core binaries (gate link sets verbatim).
xxmi_add_test(HashKatTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/HashKatTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hash.cpp)
xxmi_add_test(FlatHashMapBoundaryTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FlatHashMapBoundaryTests.cpp)
xxmi_add_test(IniParamQuirkTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/IniParamQuirkTests.cpp)
xxmi_add_test(EnumNameEdgeTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/EnumNameEdgeTests.cpp)
xxmi_add_test(PoolIndexBoundaryTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PoolIndexBoundaryTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/PoolIndex.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hash.cpp)

# Batch 4: Core seam-extraction binaries (gate link sets verbatim).
xxmi_add_test(BindHazardBarrierTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/BindHazardBarrierTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/BindHazardBarrier.cpp)
xxmi_add_test(InputLayoutHashTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/InputLayoutHashTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/InputLayoutHash.cpp
            ${CMAKE_SOURCE_DIR}/Core/Hash.cpp)
xxmi_add_test(DrawRegionMathTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/DrawRegionMathTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/DrawRegionMath.cpp)
xxmi_add_test(PageVersionedCacheTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PageVersionedCacheTests.cpp)
xxmi_add_test(ResourceRegionCacheTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ResourceRegionCacheTests.cpp)
xxmi_add_test(FuzzyMatchTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FuzzyMatchTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/FuzzyMatch.cpp)
xxmi_add_test(SubresourceTrackingTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/SubresourceTrackingTests.cpp)
xxmi_add_test(PendingBindMasksTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PendingBindMasksTests.cpp)
xxmi_add_test(CacheReadTypesTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/CacheReadTypesTests.cpp)
xxmi_add_test(SpareBufferTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/SpareBufferTests.cpp)
xxmi_add_test(UavCounterTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/UavCounterTests.cpp)
xxmi_add_test(BoundSlotTableTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/BoundSlotTableTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/BoundSlotTable.cpp)
xxmi_add_test(GpuWriteTargetsTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/GpuWriteTargetsTests.cpp)
xxmi_add_test(FilterIndexLookupTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/FilterIndexLookupTests.cpp)
xxmi_add_test(ShaderFixesIndexTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/ShaderFixesIndexTests.cpp)
xxmi_add_test(SoundMathTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/SoundMathTests.cpp)
xxmi_add_test(WavDiagnosisTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/WavDiagnosisTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Sound/WavDiagnosis.cpp)
xxmi_add_test(BackgroundWorkerTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/BackgroundWorkerTests.cpp
            ${CMAKE_SOURCE_DIR}/Core/Threading/BackgroundWorker.cpp
    LIBS Threads::Threads)
xxmi_add_test(PendingResultTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PendingResultTests.cpp
    LIBS Threads::Threads)
xxmi_add_test(AsyncApplyBudgetTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/AsyncApplyBudgetTests.cpp
    LIBS Threads::Threads)
xxmi_add_test(PendingGroupTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/core/PendingGroupTests.cpp
    LIBS Threads::Threads)
xxmi_add_test(ParseInfraTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ParseInfraTests.cpp
    LIBS xxmi_script)
xxmi_add_test(ArgumentReaderTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ArgumentReaderTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ResourceTargetParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ResourceTargetParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ResourceCopyParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ResourceCopyParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ResourceDirectiveParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ResourceDirectiveParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(PoolParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/PoolParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(FilterParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/FilterParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(SlotParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/SlotParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(LayoutParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/LayoutParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(DrawParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/DrawParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(StoreParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/StoreParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ClearViewParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ClearViewParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(RunShaderParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/RunShaderParseTests.cpp
    LIBS xxmi_script)
xxmi_add_test(OptionParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/OptionParseTests.cpp
    LIBS xxmi_script)
xxmi_add_test(OverrideParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/OverrideParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(SoundParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/SoundParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(FixedKeywordParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/FixedKeywordParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ExpressionParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ExpressionParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(ShaderTargetParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/ShaderTargetParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(OperandTokenParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/OperandTokenParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(AssignmentParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/AssignmentParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(SoundOperandParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/SoundOperandParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(FlowControlParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/FlowControlParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(RunCommandListParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/RunCommandListParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(FrameAnalysisParseTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/FrameAnalysisParseTests.cpp
            ${CMAKE_SOURCE_DIR}/tests/support/RuntimeBackendStubs.cpp
    LIBS xxmi_script)
xxmi_add_test(CommandListInsertionTests
    SOURCES ${CMAKE_SOURCE_DIR}/tests/script/CommandListInsertionTests.cpp
    LIBS xxmi_script)
