# DXBC Bounds Checks

DXBC is the container format of compiled D3D11 shader bytecode.
The DLL checks the sizes and offsets in a DXBC buffer before it reads them.
There is no new key.

## Assembling and disassembling

A buffer is rejected when it is shorter than the 32-byte header, when its chunk offset table does not fit or when it has no shader code chunk.
Assembly also rejects a code chunk that runs past the end of the buffer.
A chunk whose header lies outside the buffer is skipped.

## HLSL decompiling

The decompiler checks the header and the chunk offset table, and skips a chunk whose header lies outside the buffer.
It does not decompile a buffer without a shader code chunk.
It does not check the contents of a chunk.

## Messages

| Message | When |
|---------|------|
| `disassembly failed. Error: <code>` | A shader could not be disassembled. `<code>` is hexadecimal; `1` means the bytecode is not a usable DXBC container. Level `info`. |
| `error while decompiling.` | A shader could not be decompiled to HLSL. |
| `Error assembling <path>: assembler: Bad shader binary` | Shown in the overlay for a replacement assembly file. |
| `Error assembling ShaderRegex patched <hash>-<type>`, with `assembler: Bad shader binary` | Shown in the overlay for a shader that `[ShaderRegex]` patched. |
