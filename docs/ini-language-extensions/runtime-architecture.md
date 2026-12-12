# Script and graphics architecture

The shared script runner executes a \`ScriptProgram\` against an \`ExecutionContext\`. The context carries a graphics API, an event type, optional draw metadata, and the current execution phase. Graphics backends can expose capabilities such as skipping the active draw. Native resources remain in the backend context and are borrowed for the run.

| Area | Responsibility |
| --- | --- |
| \`Script/Ini\` | Reads ordered lines and case-insensitive settings, with the host supplying the INI dialect's section and include policies. |
| \`Core/Runtime\` | Runs programs, follows linked programs, enforces the recursion limit, and handles aborts. |
| \`Core/Expressions\`, \`Script/Expressions\` | Core defines the expression interface; Script parses numeric literals. |
| \`Core/Variables\` | Defines variable values and scopes, including the storage used by INI globals and persistence. |
| \`Core/Commands\`, \`Script/Commands\` | Core defines script commands and selects pre/post branches; Script dispatches INI command parsers in precedence order. |
| \`Graphics/Common\` | Defines API identifiers, graphics events, and draw/dispatch metadata. |

## Backend integration

\`Graphics/DirectX11\` owns INI configuration loading and the existing DX11 command compiler. Its script backend adapts draw, dispatch, clear, and present events, and supplies frame-analysis tracing and profiling. The INI shader, resource, and pool operations and their expression operands remain DX11-specific.

\`Graphics/DirectX12\` owns the package's DX12 device entry points and queue handoff from DXGI. The native device, command-list and queue proxies and their resource handling come from \`ThirdPartyLibs/ReShade\`. Native DX12 event hookup, pipeline state tracking for scripts, and DX12 command bindings remain future work.

A Lua frontend can target the same \`ScriptProgram\` and \`ExecutionContext\`. It will need its own language bindings and a backend capability for each graphics operation it exposes.

## Portable regression checks

Run the following from the repository root with a C++20 compiler.

\`\`\`sh
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/script/ScriptRuntimeTests.cpp Core/Runtime/*.cpp Core/Variables/*.cpp \\
  Core/Expressions/*.cpp \\
  Script/Commands/*.cpp Script/Expressions/*.cpp Script/Ini/IniParser.cpp \\
  Script/Ini/IniDocument.cpp Script/Ini/IniProgram.cpp Script/Host/IniHost.cpp \\
  Core/Hash.cpp Core/PoolIndex.cpp Core/Commands/CopyCommandList.cpp \\
  -o /tmp/xxmi-script-runtime-tests
/tmp/xxmi-script-runtime-tests
\`\`\`

The gate links the Core translation units as plain objects. The Core tests define their own \`main()\` and run separately as the Core regression set, one binary per command family. Same flag set, plus \`-I.\` for the repo-root includes:

\`\`\`sh
# Core utilities (Hash, FlatHashMap, EnumName, ShaderRegexText, IniParam, PoolIndex) via the combined CoreTests.cpp:
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/CoreTests.cpp Core/Hash.cpp Core/PoolIndex.cpp -o /tmp/core-tests && /tmp/core-tests
# Command families (one binary each, plus the Script TUs the test links):
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/FlowCommandsTests.cpp -o /tmp/t1 && /tmp/t1
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/RunCommandsTests.cpp Core/Runtime/ScriptProgram.cpp \\
  Core/Runtime/ScriptRuntime.cpp tests/support/RuntimeBackendStubs.cpp -o /tmp/t2 && /tmp/t2
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/IfCommandTests.cpp Core/Runtime/ScriptProgram.cpp \\
  Core/Runtime/ScriptRuntime.cpp Core/Runtime/FlowControl.cpp \\
  Core/Variables/ScriptVariable.cpp Core/Variables/VariableStorage.cpp \\
  tests/support/RuntimeBackendStubs.cpp -o /tmp/t3 && /tmp/t3
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/CopyCommandListTests.cpp Core/Commands/CopyCommandList.cpp \\
  Core/Runtime/ScriptProgram.cpp Core/Runtime/ScriptRuntime.cpp \\
  Core/Runtime/FlowControl.cpp Core/Variables/ScriptVariable.cpp \\
  Core/Variables/VariableStorage.cpp -o /tmp/t4 && /tmp/t4
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/AssignmentCommandsTests.cpp Core/Variables/ScriptVariable.cpp \\
  tests/support/RuntimeBackendStubs.cpp -o /tmp/t5 && /tmp/t5
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/PoolVariableOperationTests.cpp Core/Variables/ScriptVariable.cpp \\
  -o /tmp/t6 && /tmp/t6
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/PoolCopyOperationTests.cpp -o /tmp/t7 && /tmp/t7
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/PoolRangeCopyTests.cpp -o /tmp/t8 && /tmp/t8
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/ResetPerFrameLimitsTests.cpp -o /tmp/t9 && /tmp/t9
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/FilterCopyTests.cpp -o /tmp/t10 && /tmp/t10
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/InputActionTests.cpp Core/Input/InputAction.cpp \\
  Core/Input/InputActions.cpp tests/support/RuntimeBackendStubs.cpp \\
  -o /tmp/t11 && /tmp/t11
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/OverrideTests.cpp Core/Overrides/Override.cpp \\
  Core/Overrides/KeyOverride.cpp Core/Overrides/PresetOverride.cpp \\
  Core/Overrides/OverrideTransition.cpp Core/Overrides/OverrideGlobalSave.cpp \\
  tests/support/RuntimeBackendStubs.cpp -o /tmp/t12 && /tmp/t12
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I. \\
  tests/core/HuntingTests.cpp Core/Hunting/HuntingToggles.cpp \\
  Core/Hunting/TuneValues.cpp Core/Hunting/MarkingModeCycle.cpp \\
  Core/Hunting/HuntingBuffers.cpp tests/support/RuntimeBackendStubs.cpp \\
  -o /tmp/t13 && /tmp/t13
\`\`\`

The `make test` target (root Makefile) is the CMake/CTest equivalent of these commands: it builds the full test set with the same flags (C++20, -Wall -Wextra -Werror, ASan/UBSan) and runs them via ctest. The raw clang++ commands above remain the ground truth; the CMake path automates the same proof for CI and Linux validation.

Use the Windows build and a DX11 application to validate the DLL entry points and graphics behavior. The portable checks exercise the script layer in isolation.
