#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include "PathCapacity.h"

struct ShaderModelCacheEntry {
	std::string shaderModel;
};

struct ShaderState
{
	static constexpr uint64_t DEFAULT_SHADER_CACHE_READ_AHEAD = 128 * 1024;

	wchar_t SHADER_PATH[PATH_CAPACITY]{};
	wchar_t SHADER_CACHE_PATH[PATH_CAPACITY]{};
	int EXPORT_HLSL = 0;		// 0=off, 1=HLSL only, 2=HLSL+OriginalASM, 3= HLSL+OriginalASM+recompiledASM
	bool EXPORT_SHADERS = false;
	bool EXPORT_FIXED = false;
	bool EXPORT_BINARY = false;
	bool CACHE_SHADERS = false;
	uint64_t SHADER_CACHE_READ_AHEAD = DEFAULT_SHADER_CACHE_READ_AHEAD;	// bytes; the ini loader always sets it
	bool DISABLE_REGEX_CACHE = false;
	bool async_shader_regex = false;
	bool DumpUsage = false;
	bool assemble_signature_comments{};
	bool disassemble_undecipherable_custom_data{};
	bool patch_cb_offsets{};
	int recursive_include{};

	std::unordered_map<uint64_t, ShaderModelCacheEntry> mShaderModelCache;
};
