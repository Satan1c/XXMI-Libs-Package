#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <charconv>
#include <string>
#include <vector>

namespace xxmi {

// A section starts with a four byte signature and the size of its data.
inline constexpr size_t DXBC_SIGNATURE_SIZE = 4;
inline constexpr size_t DXBC_SECTION_HEADER_SIZE = DXBC_SIGNATURE_SIZE + sizeof(uint32_t);

// Whether the section at offset lies within the blob.
// Both the offset and the section size come from the game,
// so the header must be inside the blob before the size is read.
inline bool dxbc_section_fits(const void *blob, const size_t length, const size_t offset)
{
	if (offset > length || length - offset < DXBC_SECTION_HEADER_SIZE)
		return false;

	uint32_t size = 0;
	std::memcpy(&size, static_cast<const uint8_t*>(blob) + offset + DXBC_SIGNATURE_SIZE, sizeof(size));

	return size <= length - offset - DXBC_SECTION_HEADER_SIZE;
}

}

// Shader-assembly text transforms moved from Graphics/DirectX11/Shaders/ShaderRegex.cpp.
// std::string only: no pcre2, no D3D. LogInfo calls dropped.
//
// NOTE: find_dcl_end keeps the original behaviour, including the bug: when no
// "\ndcl_" is found, rfind returns npos and find(npos + 1) wraps to searching from index 0,
// so a text that still has a newline returns true at that position instead of failing.
// The npos arithmetic is preserved deliberately.


namespace xxmi::core {

typedef std::vector<std::string> ShaderRegexDeclarations;

inline bool get_shader_model(std::string *asm_text, std::string *shader_model)
{
	size_t shader_model_pos;

	for (
		shader_model_pos = asm_text->find("\n");
		shader_model_pos != std::string::npos && (*asm_text)[shader_model_pos + 1] == '/';
		shader_model_pos = asm_text->find("\n", shader_model_pos + 1)
	) {}

	if (shader_model_pos == std::string::npos)
		return false;

	*shader_model = asm_text->substr(shader_model_pos + 1, asm_text->find("\n", shader_model_pos + 1) - shader_model_pos - 1);
	return true;
}

inline bool find_dcl_end(const std::string *asm_text, size_t *dcl_end_pos)
{
	*dcl_end_pos = asm_text->rfind("\ndcl_");
	*dcl_end_pos = asm_text->find("\n", *dcl_end_pos + 1);

	if (*dcl_end_pos == std::string::npos)
		return false;

	return true;
}

inline bool insert_declarations(std::string *asm_text, const ShaderRegexDeclarations *declarations)
{
	size_t dcl_end;
	bool patch = false;

	if (!find_dcl_end(asm_text, &dcl_end))
		return false;

	for (const std::string &decl : *declarations) {
		const std::string insert_str = std::string("\n") + decl;

		if (asm_text->find(insert_str + std::string("\n")) != std::string::npos)
			continue;

		asm_text->insert(dcl_end, insert_str);
		dcl_end += insert_str.size();

		patch = true;
	}

	return patch;
}

inline bool find_dcl_temps(const std::string *asm_text, size_t *dcl_temps_pos)
{
	*dcl_temps_pos = asm_text->find("\ndcl_temps ", 0);

	if (*dcl_temps_pos == std::string::npos)
		return false;

	return true;
}

inline unsigned get_dcl_temps(const std::string *asm_text)
{
	size_t dcl_temps;

	if (!find_dcl_temps(asm_text, &dcl_temps))
		return 0;

	const size_t digits_start = std::min(dcl_temps + 11, asm_text->size());
	const size_t digits_end = std::min(digits_start + 4, asm_text->size());
	unsigned count = 0;

	// A malformed count is treated as no dcl_temps; std::stoul would throw out of the hook.
	const auto parsed = std::from_chars(asm_text->data() + digits_start, asm_text->data() + digits_end, count);
	if (parsed.ec != std::errc())
		return 0;

	return count;
}

inline bool update_dcl_temps(std::string *asm_text, const size_t new_val)
{
	size_t dcl_temps, dcl_end;

	if (find_dcl_temps(asm_text, &dcl_temps)) {
		dcl_temps += 11;
		const size_t dcl_temps_end = asm_text->find("\n", dcl_temps);
		asm_text->replace(dcl_temps, dcl_temps_end - dcl_temps, std::to_string(new_val));
		return true;
	}

	if (!find_dcl_end(asm_text, &dcl_end))
		return false;

	const std::string insert_str = std::string("\ndcl_temps ") + std::to_string(new_val);
	asm_text->insert(dcl_end, insert_str);

	return true;
}

}
