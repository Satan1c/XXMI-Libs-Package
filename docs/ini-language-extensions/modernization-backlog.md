# C++20 modernization backlog

Deferred from the 2026-12-11 C++20 modernization pass
(thoughts/shared/designs/2026-12-11-cpp20-modernization-design.md, Batch D;
execution plan thoughts/shared/plans/2026-12-11-cpp20-modernization.md).
These markers are known tech debt, not oversights. Counts below are from
the post-triage tree: word-boundary census over *.cpp/*.h in Core, Script,
Graphics, D3D_Shaders, HLSLDecompiler, Injector, InjectorLib,
BinaryDecompiler, Platform. The four `.XXX` filename literals in
FrameAnalysis.cpp are excluded as non-markers.

Baseline at plan start: 252 (TODO 149, FIXME 56, XXX 47, HACK 0).
After batches A-D: 221 (TODO 136, FIXME 54, XXX 35, HACK 0).
After the marker campaign (this revision): 207 (TODO 134, FIXME 48, XXX 25, HACK 0).

## Marker campaign (2026-12-11)

The 221 remaining markers were triaged by two parallel passes into five
buckets. Bucket A (19 mechanical, single-file, verified against the cited
MSDN/DX docs) and the safe subset of bucket B (bounded, no design
decisions) were resolved in commits 30d0ad57, f8c41b43 and 0bebbe34.

### Resolved in the campaign

- Mismatch #13 (region cache capacity floor) - 3b023092.
- Mismatch #14 (FuzzyMatch Core extraction) - a0d7ab16.
- Batch A (12 markers, 30d0ad57): vJoinInstanceID SPR entry and
  AssemblerParseError throws (D3D_Shaders/Assembler.cpp), declarative
  duplicate-key whitelist + PCRE2 ALLOPTIONS log (IniHandler.cpp),
  PCRE2 JIT confirmation (ShaderRegex.cpp), XXX sync-note pairs demoted
  (CommandList.cpp), texture format recorded via QueryInterface+GetDesc
  (D3D11CustomResource.cpp), truncated comment completed
  (D3D11ResourceCreation.cpp), CreateIniParamResources HRESULT warned
  (D3D11ScriptResources.cpp), util.cpp:92 prefix removed.
- `decompiled` -> `asmText` rename + find_next_header TODO demotion
  (f8c41b43).
- EnumName constexpr tables + span lookups (0bebbe34, 27 tables; the
  step-8 count of 26 was low by one).

### Bucket C - needs-design (65 markers)

Every remaining marker in the census is listed below, one row per file.
Line numbers are post-triage (batch D deletions shifted some sites);
campaign fixes shifted a few more (see git log). These are the large
refactors; each needs its own design step.

| Marker | Location | What it wants |
|--------|----------|---------------|
| TODO | Core/Variables/ScriptVariable.h:20 | Additional types, such as hash |
| FIXME/TODO/XXX | Graphics/DirectX11/util.cpp:12, 92, 109, 183, 228, 292, 404, 523, 653 | Move any dependencies from these headers into common:; LogWarning("wfopen_ensuring_access only supports ope... |
| TODO | Graphics/DirectX11/D3D11Context.cpp:699, 703, 1408 | Record stats on unordered access view usage; Record stats; Add a command list here, but we probably actualy... |
| FIXME | Graphics/DirectX11/iid.cpp:14, 84 | Check if any of these require a minimum 10.x SDK version; IID_IDXGIFactory6, Supposed to be in dxgi1_6.h, b... |
| TODO | Graphics/DirectX11/D3D11ScriptBackend.h:70 | Cursor info and resources would be better off being cached |
| TODO/XXX | Graphics/DirectX11/Resources/D3D11CustomResource.cpp:231, 319, 352, 716, 996, 1000, 1002, 1004-1006 | Research for possible usefulness of RAM caching of loaded files.; We are not creating a view with DirecXTK ... |
| TODO/XXX | Graphics/DirectX11/Resources/D3D11ResourceCreation.cpp:55-56, 295 | Add overrides for BindFlags since they can affect the stereo mode.; This is only used for hash tracking, wh... |
| TODO | Graphics/DirectX11/Resources/D3D11ContextResources.cpp:687 | Track resource hash updates |
| TODO/XXX | Graphics/DirectX11/Resources/ResourceHash.cpp:727, 1182, 1369, 1424, 1443, 1452, 1501, 1520, 1526, 1549, 1726, 1756 | We might consider an ini setting to disable this fallback for; Need to think about the implications of; We ... |
| TODO | Graphics/DirectX11/Resources/ResourceHash.h:115, 562, 601 | If we are sure we understand all possible differences between; Support more operand types, such as texture/... |
| TODO | Graphics/DirectX11/globals.h:133 | We can probably merge this into ShaderReloadMap |
| FIXME | Graphics/DirectX11/Diagnostics/Overlay.cpp:714 | ? This one is stored as a handle, not a hash: |
| FIXME/TODO | Graphics/DirectX11/Diagnostics/FrameAnalysis.cpp:1262, 1373, 1499, 1823, 2423, 2672, 2745, 2765, 2792 | Unusual field sizes:; We should wrap the input layout object to get the correct format (and; Appropriate gr... |
| TODO | Graphics/DirectX11/Diagnostics/Hunting.cpp:548, 1039 | Add #defines for IniParams; Allow the decompiler to parse the patched CB offsets |
| TODO | Graphics/DirectX11/Diagnostics/profiling.cpp:374, 424 | GPU time spent |
| TODO | Graphics/DirectX11/Diagnostics/D3D11ContextHunting.cpp:437 | Record UAV stats |
| TODO | Graphics/DirectX11/Shaders/D3D11ShaderOverrides.cpp:74 | Add alternate filter type where the depth |
| FIXME/TODO | Graphics/DirectX11/Shaders/D3D11ShaderReplacement.cpp:282, 560, 792, 1188 | Add #defines for StereoParams and IniParams; We have some very similar data structures that we should merge... |
| FIXME/TODO | Graphics/DirectX11/Shaders/ShaderRegex.cpp:3, 70, 106, 112-113, 175, 484 | #include "../globals.h" // For ShaderOverride This should be in a s...; Use callback to confirm that JIT do... |
| TODO/XXX | Graphics/DirectX11/Shaders/D3D11CustomShader.cpp:123, 214, 239 | get it's own function for now - Refactor out the common code; If we allow the compilation to be customised ... |
| FIXME/TODO/XXX | Graphics/DirectX11/Commands/CommandList.cpp:160, 192, 2009, 2559, 2792-2793, 2825-2826, 2830, 3375, 4483, 5258, 5268, 6156-6157, 6160, 6167, 6401, 6450-6451, 6478, 6480, 6481, 7631, 7713, 7717, 7818, 7823, 7919, 7936, 8028, 8088, 8218, 8311, 8316, 8382, 8470, 8522, 9683 | This should itself ignore any checktextureoverrides; Merge adjacent commands if possible, e.g. all the; mOr... |
| TODO/XXX | Graphics/DirectX11/Commands/CommandList.h:125, 1192, 1198, 1810 | If this is ever used for a purpose other than ShaderRegex in the fu...; people to use it and don't document... |
| XXX | Graphics/DirectX11/Commands/D3D11DrawHooks.cpp:480 | Not using ProcessShaderOverride() as a |
| FIXME/TODO | Graphics/DirectX11/Commands/D3D11Expressions.cpp:1250, 1413, 1793 | Ternary if operator; throw CommandListSyntaxError(L"Implement left-associative unary ope...; Pretty print r... |
| FIXME | Graphics/DirectX11/Commands/Override.cpp:573 | Clean up the wide vs sensible string mess and remove this duplicate... |
| FIXME/TODO | Graphics/DirectX11/IniHandler.cpp:103, 748, 771, 1193, 1222, 1604, 1655, 1695, 1720, 2434, 2462, 2465, 2479, 2509, 2520, 2616, 2661, 2907, 3828, 3867, 3907, 3953, 4051, 4328, 4635, 4828, 4976 | Make this declarative; Get rid of all the wide character strings that the old ini; Helper functions to pars... |
| FIXME/TODO | Graphics/DXGI/dxgi.cpp:109, 243, 623, 649 | Allow add-ons to change the color space (by calling 'SetColorSpace'...; This may disable flipping (and use ... |
| XXX | D3D_Shaders/stdafx.h:55, 71 | Beware that bitfield packing is not defined in |
| FIXME/TODO/XXX | D3D_Shaders/Assembler.cpp:31, 35, 68, 326, 329, 931-932, 974, 983, 1058, 1082-1084, 1092, 1146, 1164, 1184, 1241, 1935-1938, 2012, 2041 | variants; more cases still require verification (see below).; Write test case to verify and add variants fo... |
| XXX | D3D_Shaders/SignatureParser.cpp:95 | Tesselation domain/hull shaders. These numbers don't match up |
| FIXME/TODO/XXX | HLSLDecompiler/cmd_Decompiler/cmd_Decompiler.cpp:53, 230, 277, 412, 478, 504, 509, 560, 582 | (at the moment we always force):; This is a bit of a waste - we convert from a vector<char> to; from the as... |
| FIXME/TODO/XXX | HLSLDecompiler/DecompileHLSL.cpp:70, 93, 224, 1623, 1893, 2001, 3792, 4247, 4283, 4542, 4954, 5012, 5321, 5447, 5506, 5528, 5536, 5541, 5551, 5926, 5957 | Missing types added for primitive type StructuredBuffers, but not y...; Add support for double, doubleN, do... |
| TODO | Graphics/DirectX11/Input/input.h:65 | remove use of callbacks by making them InputAction subclasses. |
| TODO | Graphics/DirectX11/Input/input.cpp:154 | Determine if an alternate thread can properly provide time. That wo... |
| XXX | Platform/Windows/Os/cursor.cpp:122 | Should we use GetParent or GetAncestor? GetParent can |
| TODO | Platform/Windows/Os/lock.cpp:82, 170, 182, 400 | If we get any more of these put them in a list; Search the graph of cached stacks to find all the; helps. C... |

### Bucket D - investigate (57 markers)

Bounded-but-unverified work: each marker is a question that needs research
before the code changes. Grouped by the investigation they need:

- SDK-version questions: iid.cpp (does IDXGIFactory6 need 10.x SDK),
  ShaderRegex.cpp (JIT callback confirmation - pcre2 docs confirm
  PCRE2_INFO_JITSIZE is the per-pattern signal; the compile-site check
  landed in 30d0ad57, the match-site marker at :113 stays until the
  callback path is designed).
- Bit-collision investigations: Assembler.cpp:1935-1938 (globalFlags -
  the docs' D3D_SHADER_REQUIRES_* bits collide with the existing
  dcl_globalFlags keyword->bit encoding, e.g. forceEarlyDepthStencil
  ->0x04; guessing bits silently corrupts assembled bytecode with no
  CI-detectable failure; keyword spellings for newer flags are not in
  the cited docs).
- Behaviour-pinning investigations: CommandList.cpp:2009<->3907 (sampler
  count), 6401<->6481<->9683 (UAV counters), 7919<->8218 (UAV flags),
  1192<->8382 (MSAA resolve), 1424<->115 (desc copy).
- Cross-module merges: FrameAnalysis.cpp field-size wrapping,
  D3D11ShaderReplacement.cpp:282/560/792/1188 (StereoParams/IniParams
  #defines, data-structure merge), ShaderRegex.cpp:3 (globals.h include
  in a shader TU).

### Bucket E - wontfix / dormant (18 markers)

- Graphics/Platform: 163 markers in the census were re-checked; the
  residual 18 in the E family are informational (bitfield-packing notes
  in stdafx.h, log-line descriptions) or dormancy markers (see below).
- shaders/tools: 58 markers re-checked; the residual family are
  "this is a known limitation" notes in DecompileHLSL.cpp and
  D3D_Shaders/Assembler.cpp that are accurate as written.

Note: ShaderRegex.cpp:113 (match-site JIT confirmation) stays in bucket D;
the compile-site check landed in 30d0ad57, but the per-match signal needs
the PCRE2 callback + stack design.

## Assessed and deferred (with evidence)

- C++20 modules - wrong shape for implementation-heavy TUs dominated by
  SDK/ReShade includes (design: "Assessed and deferred").
- std::format/from_chars migration - printf-based logging layer; the
  6,842-line DecompileHLSL.cpp TU is its own project.
- char8_t/UTF-8 migration - the INI format, Win32/D3D boundary and the
  wide-character ini API pin the wide side.
- EnumName_t[] constexpr tables - DONE in 0bebbe34 (27 tables; the
  earlier count of 26 was low by one). The span/size-based lookup
  overloads landed in the same commit; sentinel removal at call sites
  is a follow-up, not a blocker.
- concepts / [[likely]] / [[assume]] - no profiling evidence of a hot
  branch; speculative.

## Dormancy (deliberate, do not "clean up")

- Platform/Windows/Root/ReShadeRuntime.cpp:88 - d3d12 hook registration commented out.
- Platform/Windows/Root/exports.def - d3d12 export ordinals section (commented).
- Graphics/DXGI/dxgi.cpp:585-590, 622-624 - DXGISwapChain proxy comments.

## Resolved in step 8 (for the record)

- Batch A: std::clamp, std::bit_ceil, starts_with/ends_with pool check,
  dead GetIniWstring deleted, stdafx boilerplate TODOs dropped.
- Batch B: constinit CRC32C table, transparent INI functors (view-only -
  the plan's dual overload set is ambiguous for const wchar_t* lookups),
  std::span utf8_first_line_to_wstring, wstring_view params in IniHost and
  IniHandler lookup entry points.
- Batch C: assembler header bounds checks, D3D12ScriptCommand stub deleted,
  process-wide terminate handler installed, CreateAsmTextFile catch
  documented.
- Batch D: informational XXX markers converted to plain comments, 38
  obsolete commented-out blocks deleted (160 lines), this backlog created.