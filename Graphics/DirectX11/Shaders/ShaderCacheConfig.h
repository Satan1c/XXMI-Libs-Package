#pragma once

#include <cstdint>
#include <windows.h>

// The ini settings the packed cache stores read, copied while holding G->locks.mCriticalSection.
// A config reload rewrites the originals under that lock,
// so file IO that runs without it must use this copy instead of reading G:
struct ShaderCacheConfig {
	wchar_t cache_path[MAX_PATH];
	uint64_t read_ahead;
	bool cache_shaders;
	bool disable_regex_cache;
	uint32_t regex_hash;

	// shader_regex_group_index.size(), to bound cached match ids:
	size_t regex_group_count;
};

// The caller must hold G->locks.mCriticalSection.
ShaderCacheConfig shader_cache_config_snapshot();
