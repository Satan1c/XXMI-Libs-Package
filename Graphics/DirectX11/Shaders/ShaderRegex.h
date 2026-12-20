#pragma once

#include <cstdint>
#include <pcre2.h>
#include "Graphics/DirectX11/Commands/CommandListType.h"
#include "Graphics/DirectX11/util.h"
#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include "Core/ShaderText.h"
#include <array>
#include <cfloat>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <d3d11_1.h>

// Matching and substituting that survive a JIT stack overflow.
// The default 32K JIT stack overflows on large shaders, which would read as "no match" and leave a shader that should be patched untouched.
// Each thread gets its own larger JIT stack (a JIT stack must not be shared between threads),
// and a call that still overflows is retried once with the interpreter, which has no such limit.
int shader_regex_match(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length,
		pcre2_match_data *match_data);

// output_length is the buffer capacity on entry, as for pcre2_substitute():
int shader_regex_substitute(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length, uint32_t options,
		pcre2_match_data *match_data, PCRE2_SPTR replacement, PCRE2_SIZE replacement_length,
		PCRE2_UCHAR *output, PCRE2_SIZE *output_length);

namespace xxmi { class RunLinkedCommandList; }

enum class ShaderRegexCache {
	NO_CACHE,
	NO_MATCH,
	MATCH,
	PATCH
};

// Why load_shader_regex_cache() fell through to NO_CACHE.
// Lets callers and diagnostics tell an ordinary cold-cache miss apart from a corrupted read or a deliberately disabled cache so an adaptive/failure path can react:
enum class ShaderRegexCacheFailureReason {
	NONE,
	DISABLED,             // cache_shaders off or DISABLE_REGEX_CACHE on
	NO_CACHE_PATH,        // SHADER_CACHE_PATH not configured
	INVALID_STAGE,        // shader stage is not a known D3D11 stage
	STALE_GENERATION,     // cache present and well formed, but for a previous ShaderRegex generation - normal after a config edit
	CORRUPT_METADATA,     // cache absent, unreadable, or failed validation
	NO_RECORD,            // no cached record for this shader (cold miss)
	MATCH_POOL_OOB,       // cached match ids point outside the current group index
	RECORD_NO_BYTECODE,   // PATCH record whose bytecode was never assembled
	BLOB_READ_FAILED,     // patched bytecode could not be read back from the blob
};

bool get_shader_model_from_bytecode(const void* data, size_t size, std::string* out_model);

enum class ShaderConstantBufferType : uint8_t
{
	NONE              = 0,
	IMMEDIATE_INDEXED = 1,
	DYNAMIC_INDEXED   = 2
};

struct ShaderConstantBuffer
{
	ShaderConstantBufferType type = ShaderConstantBufferType::NONE;
	uint32_t size = 0;
};

enum class ShaderResourceType : uint8_t
{
	NONE       = 0,
	TYPED      = 1,
	STRUCTURED = 2,
	RAW        = 3
};

struct ShaderResource
{
	ShaderResourceType type = ShaderResourceType::NONE;

	// Always D3D_SRV_DIMENSION_BUFFEREX for ShaderResourceType::RAW.
	// Always D3D_SRV_DIMENSION_BUFFER for ShaderResourceType::STRUCTURED.
	D3D_SRV_DIMENSION dimension = D3D_SRV_DIMENSION_UNKNOWN;

	// Only meaningful for ShaderResourceType::STRUCTURED.
	uint32_t stride = 0;
};

struct ShaderSlotRange
{
	uint32_t first = 0;
	uint32_t last = 0;
	uint32_t count = 0;

	void include(uint32_t slot) noexcept
	{
		if (count == 0)
			first = last = slot;

		if (slot < first)
			first = slot;

		if (slot > last)
			last = slot;

		++count;
	}
};

struct ShaderBindings
{
	std::array<ShaderConstantBuffer, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT> constant_buffers{};
	std::array<ShaderResource, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT> resources{};

	ShaderSlotRange constant_buffer_slots{};
	ShaderSlotRange resource_slots{};
};

void link_shader_regex_groups_without_patterns(const wchar_t* shader_type, const std::string* shader_model, UINT64 hash, bool* decompilation_required);
// cache_result controls whether the match set is written to the packed ShaderRegex cache.
// It must be false for the hunting/dump path,
// which re-disassembles the original shader rather than reusing the cached analysis and would therefore replace a good cache entry with a different computation.
// had_error, when given, reports that a pattern failed with a PCRE2 error: nothing is cached then, so the caller must not cache the bytecode either.
bool apply_shader_regex_groups(std::string *asm_text, const wchar_t *shader_type, const std::string *shader_model, UINT64 hash, std::wstring *tagline, bool cache_result = true, bool *had_error = nullptr);

// The tagline names the matched ini sections, so the user can tell which mod's patch failed.
void log_shader_regex_not_cached(UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline);
void log_shader_regex_error_not_cached(UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline);
// A regex error is no verdict, so it is logged instead of cached.
void save_shader_regex_outcome(UINT64 hash, const wchar_t *shader_type, bool had_error, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline);

void log_shader_regex_create_failed(UINT64 hash, const wchar_t *shader_type, HRESULT hr);

// What read_shader_regex_cache() found for one shader.
// match_ids and bytecode are only filled for MATCH and PATCH;
// reason is only meaningful for NO_CACHE:
struct ShaderRegexCacheHit {
	ShaderRegexCache verdict = ShaderRegexCache::NO_CACHE;
	ShaderRegexCacheFailureReason reason = ShaderRegexCacheFailureReason::NONE;
	bool patched = false;
	vector<uint32_t> match_ids;
	vector<byte_t> bytecode;
};

// Takes the store's own mutex only, so the caller need not hold mCriticalSection.
// Linking the result needs it:
ShaderRegexCacheHit read_shader_regex_cache(const ShaderCacheConfig &cfg, UINT64 hash, const wchar_t *shader_type);
void link_shader_regex_cache_hit(const ShaderRegexCacheHit &hit, UINT64 hash, const wchar_t *shader_type, std::wstring *tagline);
void save_shader_regex_cache_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline);
void save_shader_regex_cache_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode);
bool shader_regex_cache_flush();

typedef std::set<std::string> ShaderRegexTemps;
typedef std::set<std::string> ShaderRegexModels;

class ShaderRegexPattern {
public:
	std::shared_ptr<pcre2_code> regex;
	std::string replace;

	bool do_replace;

	// These will be used later when we implement our own advanced
	// substitution to allow matches to be used between multiple patterns
	// in the one regex group, and to apply some (very) simple arithmetic
	// to convert byte offsets to constant buffer indexes and vice versa
	std::set<std::string> named_capture_groups;

	ShaderRegexPattern();

	bool compile(std::string *pattern);
	bool named_group_overlaps(ShaderRegexTemps &other_set) const;
	xxmi::core::ShaderRegexOutcome matches(std::string *asm_text) const;
	xxmi::core::ShaderRegexOutcome patch(std::string *asm_text, const ShaderRegexTemps *temp_regs, unsigned dcl_temps) const;
};

// Keep compiled PCRE2 programs alive across INI reloads when their pattern text and compile options are unchanged.
// Call around ShaderRegex parsing so entries no longer referenced by the new configuration can be released.
void begin_shader_regex_compile_cache_reload();
void finish_shader_regex_compile_cache_reload();

// These are sorted to make sure we get consistent results between runs
// in case the user does something that winds up depending on the order:
typedef std::map<std::wstring, ShaderRegexPattern> ShaderRegexPatterns;

// ShaderRegexDeclarations moved to Core/ShaderText.h:
using ShaderRegexDeclarations = xxmi::core::ShaderRegexDeclarations;

class ShaderRegexGroup {
public:
	std::wstring ini_section;

	ShaderRegexPatterns patterns;

	ShaderRegexDeclarations declarations;
	ShaderRegexModels shader_models;
	ShaderRegexTemps temp_regs;

	float filter_index;

	CommandList command_list;
	CommandList post_command_list;
	std::shared_ptr<xxmi::RunLinkedCommandList> link;
	std::shared_ptr<xxmi::RunLinkedCommandList> post_link;

	xxmi::core::ShaderRegexOutcome apply_regex_patterns(std::string *asm_text, bool *patch) const;
	void link_command_lists_and_filter_index(UINT64 shader_hash);

	ShaderRegexGroup() :
		filter_index(FLT_MAX)
	{}
};

// Sorted to make sure that we always apply the regex patterns in a consistent
// order, in case the user writes multiple patterns that depend on each other:
typedef std::map<std::wstring, ShaderRegexGroup> ShaderRegexGroups;
extern ShaderRegexGroups shader_regex_groups;
extern std::vector<ShaderRegexGroup*> shader_regex_group_index;

// This hash is of all ShaderRegex sections and is used to determine if a
// cached shader is still valid and to avoid discarding regex patched shaders:
extern uint32_t shader_regex_hash;

bool get_shader_bindings_from_bytecode(const void* data, size_t size, ShaderBindings* out_bindings);
