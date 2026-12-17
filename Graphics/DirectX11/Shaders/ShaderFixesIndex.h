#pragma once

// The ShaderFixes directory index (Core/ShaderFixesIndex.h) for G->shaders.SHADER_PATH.
// Guarded by the index's own leaf lock, so these may be called with any other lock held.

// Re-scans G->shaders.SHADER_PATH.
// On failure the index is dropped and ShaderFixesMayContain() reports true,
// so the caller probes the file system as before.
void RebuildShaderFixesIndex();

// 'path' is a file inside G->shaders.SHADER_PATH; only its file name is looked up.
bool ShaderFixesMayContain(const wchar_t *path);

// Record a file that this DLL just wrote into G->shaders.SHADER_PATH.
void ShaderFixesIndexAdd(const wchar_t *path);
