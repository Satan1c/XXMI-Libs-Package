# Script and graphics architecture

The shared script runner executes a \`ScriptProgram\` against an \`ExecutionContext\`. The context carries a graphics API, an event type, optional draw metadata, and the current execution phase. Graphics backends can expose capabilities such as skipping the active draw. Native resources remain in the backend context and are borrowed for the run.

| Area | Responsibility |
| --- | --- |
| \`Script/Ini\` | Reads ordered lines and case-insensitive settings, with the host supplying the INI dialect's section and include policies. |
| \`Script/Runtime\` | Runs programs, follows linked programs, enforces the recursion limit, and handles aborts. |
| \`Script/Expressions\` | Defines the expression interface and parses numeric literals. |
| \`Script/Variables\` | Defines variable values and scopes, including the storage used by INI globals and persistence. |
| \`Script/Commands\` | Defines script commands, dispatches INI command parsers in precedence order, and selects pre/post branches. |
| \`Graphics/Common\` | Defines API identifiers, graphics events, and draw/dispatch metadata. |

## Backend integration

\`Graphics/DirectX11\` owns INI configuration loading and the existing DX11 command compiler. Its script backend adapts draw, dispatch, clear, and present events, supplies frame-analysis tracing and profiling, and keeps the slot-cache lifetime around the original draw. The INI shader, resource, and pool operations and their expression operands remain DX11-specific.

\`Graphics/DirectX12\` owns the package's DX12 device entry points and queue handoff from DXGI. The native device, command-list and queue proxies and their resource handling come from \`ThirdPartyLibs/ReShade\`. A DX12 script context can now host portable commands. Native DX12 event hookup, pipeline state tracking for scripts, and DX12 command bindings remain future work. Vulkan has a context scaffold that compiles without Vulkan SDK headers.

A Lua frontend can target the same \`ScriptProgram\` and \`ExecutionContext\`. It will need its own language bindings and a backend capability for each graphics operation it exposes.

## Portable regression checks

Run the following from the repository root with a C++20 compiler.

\`\`\`sh
clang++ -std=c++20 -Wall -Wextra -Werror -g -fsanitize=address,undefined \\
  Script/tests/ScriptRuntimeTests.cpp Script/Runtime/*.cpp Script/Variables/*.cpp \\
  Script/Commands/*.cpp Script/Expressions/*.cpp Script/Ini/IniParser.cpp \\
  Script/Ini/IniDocument.cpp Script/Ini/IniProgram.cpp Script/Host/IniHost.cpp \\
  Graphics/Common/GraphicsBackend.cpp \\
  Graphics/DirectX12/D3D12ScriptBackend.cpp \\
  -o /tmp/xxmi-script-runtime-tests
/tmp/xxmi-script-runtime-tests
\`\`\`

Use the Windows build and a DX11 application to validate the DLL entry points and graphics behavior. The portable checks exercise the script layer in isolation.
