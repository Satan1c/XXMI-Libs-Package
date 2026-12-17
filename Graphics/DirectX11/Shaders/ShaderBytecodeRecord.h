#pragma once

#include <cstdint>
#include <vector>
#include <windows.h>

#include "Core/ShaderCacheConfig.h"

// The ledger is deliberately NOT generation-keyed, unlike ShaderRegexCache:
// the bytecode it holds is the game's original, unpatched shader, which is valid regardless of which [ShaderRegex] sections are configured.
// So editing a regex rebuilds ShaderRegexCache but leaves this pair alone,
// and the two files do not need to be kept in sync or wiped together.
//
// Public API of the ShaderBytecodeRecord ledger;
// the on-disk format lives in Core/ShaderBytecodeRecordFormat.h.
// All functions are thread-safe (internal mutex):
void shader_bytecode_record_save(const ShaderCacheConfig &cfg, UINT64 hash, const wchar_t *shader_type,
		const std::vector<uint8_t> *bytecode);
bool shader_bytecode_record_load(UINT64 hash, const wchar_t *shader_type,
		std::vector<uint8_t> *bytecode);
bool shader_bytecode_record_flush();
