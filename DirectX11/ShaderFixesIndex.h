#pragma once

// Index of the file names in the ShaderFixes directory:
// shader creation skips file system probes for shaders with no replacement.

// Re-scans G->SHADER_PATH.
// On failure the index is dropped and ShaderFixesMayContain() reports true,
// so the caller probes the file system as before.
void RebuildShaderFixesIndex();

// 'path' is a file inside G->SHADER_PATH; only its file name is looked up.
bool ShaderFixesMayContain(const wchar_t *path);

// Record a file that this DLL just wrote into G->SHADER_PATH.
void ShaderFixesIndexAdd(const wchar_t *path);
