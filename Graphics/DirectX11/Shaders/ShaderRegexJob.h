#pragma once

#include "../../../Core/Threading/PendingResult.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct ShaderRegexRules;

// What a background analysis found.
// The render thread applies it later, under mCriticalSection:
// the job itself never links, writes the cache, or touches D3D.
struct ShaderRegexJobResult {
	// False when the analysis could not run (disassembly failed or threw): there is nothing to link or cache.
	bool analysed = false;

	std::vector<uint32_t> match_ids;
	bool patched = false;
	std::wstring tagline;

	// Kept for the fixed-assembly export, which save_shader_regex_cache_meta() writes.
	std::string asm_text;

	// Empty unless the patched text assembled.
	std::vector<uint8_t> bytecode;

	// False when the assembler dropped lines: such a partial patch must not be cached.
	bool cacheable = false;
};

using ShaderRegexJobSlot = xxmi::core::PendingResult<ShaderRegexJobResult>;

// Everything the job reads, copied so the worker never reaches G or the live groups.
struct ShaderRegexJobInput {
	std::vector<uint8_t> bytecode;
	uint64_t hash = 0;
	std::wstring shader_type;
	std::string shader_model;
	bool patch_cb_offsets = false;
	bool disassemble_undecipherable_custom_data = false;
	std::shared_ptr<const ShaderRegexRules> rules;
};

// Queues the analysis on the shared background worker.
// The slot completes with the serial of input.rules as its epoch.
std::shared_ptr<ShaderRegexJobSlot> post_shader_regex_job(ShaderRegexJobInput input);
