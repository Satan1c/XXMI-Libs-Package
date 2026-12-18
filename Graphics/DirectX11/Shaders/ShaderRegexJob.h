#pragma once

#include "../../../Core/Threading/PendingResult.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct ShaderRegexRules;

// What a background analysis found.
// The render thread applies it later, under mCriticalSection:
// the job itself never links or writes the cache, and touches D3D only to create the patched shader.
struct ShaderRegexJobResult {
	// False when the analysis could not run (disassembly failed or threw): there is nothing to link or cache.
	bool analysed = false;

	std::vector<uint32_t> match_ids;
	bool patched = false;

	// A pattern failed with a PCRE2 error: nothing of this shader is cached.
	bool had_error = false;

	std::wstring tagline;

	// Kept for the fixed-assembly export, which save_shader_regex_cache_meta() writes.
	std::string asm_text;

	// Empty unless the patched text assembled.
	std::vector<uint8_t> bytecode;

	// Created from bytecode on the worker; null when there was none or the creation failed.
	// Owning the reference here releases it on every path that drops the result unpublished.
	Microsoft::WRL::ComPtr<ID3D11DeviceChild> shader;

	// False when the assembler dropped lines, or a pattern errored: such a partial patch must not be cached.
	bool cacheable = false;
};

using ShaderRegexJobSlot = xxmi::core::PendingResult<ShaderRegexJobResult>;

// Calls one stage's Create*Shader on the device.
using ShaderCreateFn = HRESULT (*)(ID3D11Device *device, const void *bytecode, SIZE_T size,
		ID3D11ClassLinkage *linkage, ID3D11DeviceChild **shader);

// Everything the job reads, copied so the worker never reaches G or the live groups.
struct ShaderRegexJobInput {
	std::vector<uint8_t> bytecode;
	uint64_t hash = 0;
	std::wstring shader_type;
	std::string shader_model;
	bool patch_cb_offsets = false;
	bool disassemble_undecipherable_custom_data = false;
	std::shared_ptr<const ShaderRegexRules> rules;

	// The unhooked device: its creation methods are free-threaded.
	// The references live as long as the job, so the worker never uses a released device or linkage.
	Microsoft::WRL::ComPtr<ID3D11Device> device;
	Microsoft::WRL::ComPtr<ID3D11ClassLinkage> linkage;
	ShaderCreateFn create_shader = nullptr;
};

// Queues the analysis on the shared background worker.
// The slot completes with the serial of input.rules as its epoch.
std::shared_ptr<ShaderRegexJobSlot> post_shader_regex_job(ShaderRegexJobInput input);
