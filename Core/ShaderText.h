#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <cctype>
#include <cwctype>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include <cstring>
#include <algorithm>
#include <charconv>
#include <atomic>

// Shared enumeration of the D3D11 shader stages, used as the bounded,
// iterable key space for per-stage cache data (records, per-model regex hashes,
// etc).
// The underlying type is kept to a single byte so it can be stored in on-disk records without changing their layout.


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

static_assert(std::size(shader_stage_info) == static_cast<size_t>(ShaderStage::COUNT),
		"shader_stage_info must be indexed by ShaderStage");

// Fallback row for ShaderStage::INVALID so callers can ask for metadata about an unknown stage without doing their own bounds checking:
inline const ShaderStageInfo &shader_stage_info_at(const ShaderStage stage)
{
	static constexpr ShaderStageInfo invalid = {.label = L"xx", .letter = 0, .model_prefix = "xx", .dxbc_type = 0xffffffff};
	const auto i = static_cast<size_t>(stage);
	return i < static_cast<size_t>(ShaderStage::COUNT) ? shader_stage_info[i] : invalid;
}

// The labels are plain ASCII, so fold case by hand:
// the CRT's _wcsicmp is not available to the portable build.
inline bool shader_stage_label_equals(const wchar_t *a, const wchar_t *b)
{
	for (; *a && *b; a++, b++) {
		const wchar_t ca = *a >= L'A' && *a <= L'Z' ? *a + (L'a' - L'A') : *a;
		const wchar_t cb = *b >= L'A' && *b <= L'Z' ? *b + (L'a' - L'A') : *b;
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

namespace xxmi::core {

// True for the form get_shader_model_from_bytecode() builds, e.g. ps_5_0.
inline bool is_shader_model(const std::string_view model)
{
	const auto is_digit = [](const char c) { return c >= '0' && c <= '9'; };

	if (model.size() != 6 || model[2] != '_' || !is_digit(model[3]) || model[4] != '_' || !is_digit(model[5]))
		return false;

	return std::ranges::any_of(shader_stage_info, [model](const ShaderStageInfo &stage) {
		return model.starts_with(stage.model_prefix);
	});
}

} // namespace xxmi::core

// Index of the file names in the ShaderFixes directory:
// shader creation skips file system probes for shaders with no replacement.


namespace xxmi::core {

// Tries the files that can replace a shader until one loads:
// HLSL comes before assembly, and the cached binary of each before its text.
// Both functions take whether to load HLSL, and return whether they did.
template <typename LoadBinary, typename LoadText>
bool LoadFirstShaderFix(LoadBinary load_binary, LoadText load_text)
{
	for (const bool hlsl : {true, false}) {
		if (load_binary(hlsl) || load_text(hlsl))
			return true;
	}

	return false;
}

// Every member takes `lock_`, a leaf lock: nothing else is acquired while it is held,
// so callers may hold any other lock.
class ShaderFixesIndex {
public:
	// Call before listing the directory, then finish with Rebuild() or Invalidate().
	// Files added in between are kept: the listing may predate them.
	// Rebuilds are counted, so overlapping ones are safe.
	void BeginRebuild()
	{
		const std::lock_guard lock(lock_);
		rebuilds_in_progress_++;
	}

	// The names of the directory's files, without their path.
	// An empty or failed scan is not the same as an empty directory:
	// use Invalidate() when the directory could not be listed.
	void Rebuild(const std::vector<std::wstring> &file_names)
	{
		std::unordered_set<std::wstring> names;
		for (const std::wstring &file_name : file_names)
			names.insert(Key(file_name));

		const std::lock_guard lock(lock_);
		valid_ = true;
		names_ = std::move(names);
		names_.insert(pending_adds_.begin(), pending_adds_.end());
		EndRebuildLocked();
	}

	// Callers then probe the file system as before.
	void Invalidate()
	{
		const std::lock_guard lock(lock_);
		valid_ = false;
		names_.clear();
		EndRebuildLocked();
	}

	size_t Size() const
	{
		const std::lock_guard lock(lock_);
		return names_.size();
	}

	// 'path' is a file inside the directory; only its file name is looked up.
	// Reports true while the index is invalid.
	bool MayContain(const std::wstring_view path) const
	{
		const std::wstring key = Key(path);

		const std::lock_guard lock(lock_);
		return !valid_ || names_.contains(key);
	}

	// Record a file that was just written into the directory.
	void Add(const std::wstring_view path)
	{
		std::wstring key = Key(path);

		const std::lock_guard lock(lock_);
		if (rebuilds_in_progress_)
			pending_adds_.push_back(key);
		if (valid_)
			names_.insert(std::move(key));
	}

	// Windows file names are case-insensitive.
	static std::wstring Key(const std::wstring_view path)
	{
		const size_t leaf = path.find_last_of(L"\\/");
		std::wstring key(leaf == std::wstring_view::npos ? path : path.substr(leaf + 1));

		for (wchar_t &c : key)
			c = static_cast<wchar_t>(std::towlower(c));

		return key;
	}

private:
	// The adds stay listed until the last rebuild in progress ends:
	// every one of those rebuilds may have scanned before them.
	void EndRebuildLocked()
	{
		if (rebuilds_in_progress_ && --rebuilds_in_progress_ == 0)
			pending_adds_.clear();
	}

	mutable std::mutex lock_;
	bool valid_ = false;
	std::unordered_set<std::wstring> names_;
	unsigned rebuilds_in_progress_ = 0;
	std::vector<std::wstring> pending_adds_;
};

} // namespace xxmi::core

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

typedef std::set<std::string> ShaderRegexTemps;

inline bool is_capture_name_char(const char c)
{
	return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

inline void replacement_search_and_replace(std::string &str, const std::string *search, const std::string *replace)
{
	size_t pos;

	for (pos = str.find(*search); pos != std::string::npos; pos = str.find(*search, pos + 1)) {
		if (pos > 0 && (str[pos-1] == '$' || str[pos-1] == '\\'))
			continue;

		// $tmp1 is not the start of $tmp10, while ${tmp1} ends at its brace.
		const size_t end = pos + search->length();
		if (is_capture_name_char(search->back()) && end < str.size() && is_capture_name_char(str[end]))
			continue;

		str.replace(pos, search->length(), *replace);
	}
}

inline void substitute_temp_regs(std::string &replacement, const ShaderRegexTemps *temp_regs, const unsigned dcl_temps)
{
	ShaderRegexTemps::const_iterator i;
	unsigned tmp_reg = dcl_temps;
	std::string search_str, repl_str;

	for (i = temp_regs->begin(); i != temp_regs->end(); i++, tmp_reg++) {
		repl_str = std::string("r") + std::to_string(tmp_reg);

		search_str = std::string("$") + *i;
		replacement_search_and_replace(replacement, &search_str, &repl_str);

		search_str = std::string("${") + *i + std::string("}");
		replacement_search_and_replace(replacement, &search_str, &repl_str);
	}
}

}

namespace xxmi::core {

// Error is a PCRE2 failure (e.g. MATCHLIMIT), not a verdict:
// the shader stays unpatched this session, but the outcome must not be cached as NoMatch.
enum class ShaderRegexOutcome { NoMatch, Matched, Error };

inline void record_shader_regex_outcome(std::vector<uint32_t> *match_ids, bool *had_error,
		const uint32_t group_index, const ShaderRegexOutcome outcome)
{
	switch (outcome) {
	case ShaderRegexOutcome::Matched:
		match_ids->push_back(group_index);
		break;
	case ShaderRegexOutcome::Error:
		*had_error = true;
		break;
	case ShaderRegexOutcome::NoMatch:
		break;
	}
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
