#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include <atomic>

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

	return static_cast<unsigned>(std::stoul(asm_text->substr(dcl_temps + 10, 4)));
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

namespace xxmi {

// How many blocks of a one-shot list are still held back.
// The count belongs to the list: it is cleared with the list, not when the gates are built again,
// because a second build must not forget blocks that are still waiting.
// Device creation and Present can touch it from different threads.
class DeferredBlockCount {
public:
	void add() { count.fetch_add(1); }

	// A block of a destroyed list can still be released after clear(), so the count stops at zero:
	void remove()
	{
		size_t current = count.load();
		while (current && !count.compare_exchange_weak(current, current - 1)) {
		}
	}

	void clear() { count = 0; }
	bool any() const { return count != 0; }

private:
	std::atomic<size_t> count{0};
};

}
