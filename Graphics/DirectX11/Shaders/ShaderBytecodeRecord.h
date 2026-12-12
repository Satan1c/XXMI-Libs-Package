#pragma once

#include <cstdint>
#include <vector>
#include <windows.h>

// Public API of the ShaderBytecodeRecord ledger;
// the on-disk format lives in Core/ShaderBytecodeRecordFormat.h.
// All functions are thread-safe (internal mutex):
void shader_bytecode_record_save(UINT64 hash, const wchar_t *shader_type,
		const std::vector<uint8_t> *bytecode);
bool shader_bytecode_record_load(UINT64 hash, const wchar_t *shader_type,
		std::vector<uint8_t> *bytecode);
bool shader_bytecode_record_flush();
