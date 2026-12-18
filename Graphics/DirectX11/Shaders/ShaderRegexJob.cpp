#include "ShaderRegexJob.h"
#include "ShaderRegex.h"
#include "../util.h"
#include "Core/Threading/BackgroundJobLog.h"
#include "Core/Logging/log.h"
#include "../../../Core/Threading/BackgroundWorker.h"

#include <cassert>
#include <exception>
#include <utility>

// The assemble half of the analysis, as analyse_deferred_shader() does it in the synchronous path.
// A failure leaves result->bytecode empty, which the render thread reads as "matched but not patched".
static void assemble_patched_shader(const ShaderRegexJobInput &input, ShaderRegexJobResult *result)
{
	std::vector<char> asm_vector(result->asm_text.begin(), result->asm_text.end());
	std::vector<AssemblerParseError> parse_errors;
	HRESULT hr;

	try {
		hr = AssembleFluganWithSignatureParsing(&asm_vector, &result->bytecode, &parse_errors);
		if (FAILED(hr)) {
			LogOverlayW(LOG_WARNING, L"Assembling ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n",
					input.hash, input.shader_type.c_str(), hr);
			result->bytecode.clear();
			return;
		}
	} catch (const std::exception &e) {
		LogOverlayW(LOG_WARNING, L"Error assembling ShaderRegex patched %016I64x-%ls\n%ls\n%S\n",
				input.hash, input.shader_type.c_str(), result->tagline.c_str(), e.what());
		result->bytecode.clear();
		return;
	}

	// Parse errors are currently being treated as non-fatal on creation time replacement and ShaderRegex for backwards compatibility,
	// (live shader reload is fatal).
	for (auto &parse_error : parse_errors)
		LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: %S\n",
				input.hash, input.shader_type.c_str(), result->tagline.c_str(), parse_error.what());

	if (!parse_errors.empty()) {
		log_shader_regex_not_cached(input.hash, input.shader_type.c_str(), result->tagline);
		return;
	}

	result->cacheable = !result->had_error;
}

// A failed creation keeps the bytecode, so the render thread still caches the patch, but leaves shader null so nothing is published.
static void create_patched_shader(const ShaderRegexJobInput &input, ShaderRegexJobResult *result)
{
	HRESULT hr = input.create_shader(input.device.Get(), result->bytecode.data(), result->bytecode.size(),
			input.linkage.Get(), result->shader.ReleaseAndGetAddressOf());

	if (FAILED(hr)) {
		result->shader.Reset();
		log_shader_regex_create_failed(input.hash, input.shader_type.c_str(), hr);
	}
}

static ShaderRegexJobResult analyse_shader(const ShaderRegexJobInput &input)
{
	ShaderRegexJobResult result;
	ShaderRegexMatches matches;
	std::string asm_text;

	// The poster does not post without a snapshot.
	assert(input.rules);

	asm_text = BinaryToAsmText(input.bytecode.data(), input.bytecode.size(),
			input.patch_cb_offsets, input.disassemble_undecipherable_custom_data);
	if (asm_text.empty())
		return result;

	try {
		matches = match_shader_regex_rules(*input.rules, &asm_text, input.shader_model, input.hash);
	} catch (...) {
		LogWarning("Exception while applying ShaderRegex patches to %S %016I64x\n", input.shader_type.c_str(), input.hash);
		return result;
	}

	result.analysed = true;
	result.match_ids = std::move(matches.match_ids);
	result.patched = matches.patched;
	result.had_error = matches.had_error;
	result.tagline = std::move(matches.tagline);
	result.asm_text = std::move(asm_text);

	if (result.patched)
		assemble_patched_shader(input, &result);

	if (!result.bytecode.empty())
		create_patched_shader(input, &result);

	return result;
}

std::shared_ptr<ShaderRegexJobSlot> post_shader_regex_job(ShaderRegexJobInput input)
{
	auto slot = std::make_shared<ShaderRegexJobSlot>();

	install_background_job_error_logger();

	xxmi::core::background_worker().Post([slot, input = std::move(input)] {
		ShaderRegexJobResult result;

		// An escaped exception still completes the slot, as "not analysed", or the shader would stay pending for good.
		// It then goes on to the worker's error logger:
		try {
			result = analyse_shader(input);
		} catch (...) {
			slot->Complete(input.rules->serial, ShaderRegexJobResult());
			throw;
		}

		slot->Complete(input.rules->serial, std::move(result));
	});

	return slot;
}
