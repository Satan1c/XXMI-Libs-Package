#pragma once

// Shared enumeration of the D3D11 shader stages, used as the bounded,
// iterable key space for per-stage cache data (records, per-model regex hashes,
// etc).
// The underlying type is kept to a single byte so it can be stored in on-disk records without changing their layout.

#include <cstddef>
#include <cstdint>

namespace xxmi::core {

enum class ShaderStage : uint8_t {
	VS,
	HS,
	DS,
	GS,
	PS,
	CS,
	COUNT,            // number of valid stages; keep before INVALID
	INVALID = 0xff,
};

struct ShaderStageInfo {
	const wchar_t *label;        // "vs", "hs", ... (cache types, overrides)
	wchar_t letter;              // 'v', 'h', ... ([CustomShader] compile keys)
	const char *model_prefix;    // shader model string prefix (ps_5_0, ...)
	uint32_t dxbc_type;          // DXBC SHEX/SHDR version token type field
};

// Order must match ShaderStage exactly so the table can be indexed by stage.
inline constexpr ShaderStageInfo shader_stage_info[] = {
	{.label = L"vs", .letter = L'v', .model_prefix = "vs", .dxbc_type = 1},
	{.label = L"hs", .letter = L'h', .model_prefix = "hs", .dxbc_type = 3},
	{.label = L"ds", .letter = L'd', .model_prefix = "ds", .dxbc_type = 4},
	{.label = L"gs", .letter = L'g', .model_prefix = "gs", .dxbc_type = 2},
	{.label = L"ps", .letter = L'p', .model_prefix = "ps", .dxbc_type = 0},
	{.label = L"cs", .letter = L'c', .model_prefix = "cs", .dxbc_type = 5},
};

static_assert(sizeof(shader_stage_info) / sizeof(shader_stage_info[0]) == static_cast<size_t>(ShaderStage::COUNT),
		"shader_stage_info must be indexed by ShaderStage");

// Fallback row for ShaderStage::INVALID so callers can ask for metadata about an unknown stage without doing their own bounds checking:
inline const ShaderStageInfo &shader_stage_info_at(ShaderStage stage)
{
	static constexpr ShaderStageInfo invalid = {.label = L"xx", .letter = 0, .model_prefix = "xx", .dxbc_type = 0xffffffff};
	const size_t i = static_cast<size_t>(stage);
	return i < static_cast<size_t>(ShaderStage::COUNT) ? shader_stage_info[i] : invalid;
}

// The labels are plain ASCII, so fold case by hand:
// the CRT's _wcsicmp is not available to the portable build.
inline bool shader_stage_label_equals(const wchar_t *a, const wchar_t *b)
{
	for (; *a && *b; a++, b++) {
		const wchar_t ca = *a >= L'A' && *a <= L'Z' ? *a + (L'a' - L'A') : *a;
		wchar_t cb = *b >= L'A' && *b <= L'Z' ? *b + (L'a' - L'A') : *b;
		if (ca != cb)
			return false;
	}
	return *a == *b;
}

inline ShaderStage shader_stage_from_label(const wchar_t *label)
{
	if (label) {
		for (size_t i = 0; i < static_cast<size_t>(ShaderStage::COUNT); i++)
			if (shader_stage_label_equals(label, shader_stage_info[i].label))
				return static_cast<ShaderStage>(i);
	}
	return ShaderStage::INVALID;
}

inline ShaderStage shader_stage_from_letter(const wchar_t letter)
{
	for (size_t i = 0; i < static_cast<size_t>(ShaderStage::COUNT); i++)
		if (shader_stage_info[i].letter == letter)
			return static_cast<ShaderStage>(i);
	return ShaderStage::INVALID;
}

// Named for the DXBC version token's type subfield, not DXIL:
// this is read out of the shader bytecode itself by get_shader_model_from_bytecode().
inline ShaderStage shader_stage_from_dxbc_type(const uint32_t type)
{
	for (size_t i = 0; i < static_cast<size_t>(ShaderStage::COUNT); i++)
		if (shader_stage_info[i].dxbc_type == type)
			return static_cast<ShaderStage>(i);
	return ShaderStage::INVALID;
}

} // namespace xxmi::core
