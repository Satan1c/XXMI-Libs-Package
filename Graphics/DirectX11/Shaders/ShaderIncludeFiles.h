#pragma once

#include <windows.h>
#include "Core/ShaderIncludeList.h"

// Tells whether the files an HLSL shader included are still the ones it was compiled with.

// A missing file counts as changed.
bool ShaderIncludesUnchanged(const xxmi::core::ShaderIncludeList &includes);

// Whether the files included by a cached shader are unchanged; includes receives them.
// A cache without a saved list, as earlier versions wrote it, passes with an empty list.
bool CachedShaderIncludesUnchanged(const wchar_t *cache_path, xxmi::core::ShaderIncludeList *includes);

// Saves the list of included files next to a cached shader that was just written,
// and marks the cache as valid for the HLSL file with this write time.
void ValidateCachedShader(const wchar_t *cache_path, const FILETIME *hlsl_write_time, const xxmi::core::ShaderIncludeList &includes);
