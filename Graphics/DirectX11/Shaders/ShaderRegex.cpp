#include "um/d3d11TokenizedProgramFormat.hpp"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Core/Logging/log.h"
#include <atomic>
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Core/ShaderText.h"
#include <algorithm>
#include <iterator>
#include <map>
#include "Graphics/DirectX11/util.h"
#include "Core/Threading/BackgroundJobLog.h"
#include "Core/Threading/Threading.h"
#include <cassert>
#include <exception>
#include <utility>

static D3D_SRV_DIMENSION dxbc_dimension_to_srv(D3D10_SB_RESOURCE_DIMENSION d)
{
	switch (d)
	{
	case D3D10_SB_RESOURCE_DIMENSION_BUFFER:            return D3D_SRV_DIMENSION_BUFFER;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE1D:         return D3D_SRV_DIMENSION_TEXTURE1D;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE1DARRAY:    return D3D_SRV_DIMENSION_TEXTURE1DARRAY;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE2D:         return D3D_SRV_DIMENSION_TEXTURE2D;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE2DARRAY:    return D3D_SRV_DIMENSION_TEXTURE2DARRAY;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE2DMS:       return D3D_SRV_DIMENSION_TEXTURE2DMS;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE2DMSARRAY:  return D3D_SRV_DIMENSION_TEXTURE2DMSARRAY;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURE3D:         return D3D_SRV_DIMENSION_TEXTURE3D;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURECUBE:       return D3D_SRV_DIMENSION_TEXTURECUBE;
	case D3D10_SB_RESOURCE_DIMENSION_TEXTURECUBEARRAY:  return D3D_SRV_DIMENSION_TEXTURECUBEARRAY;
	case D3D11_SB_RESOURCE_DIMENSION_RAW_BUFFER:        return D3D_SRV_DIMENSION_BUFFEREX;
	case D3D11_SB_RESOURCE_DIMENSION_STRUCTURED_BUFFER: return D3D_SRV_DIMENSION_BUFFER;
	default:                                            return D3D_SRV_DIMENSION_UNKNOWN;
	}
}

static uint32_t read_u32(const uint8_t* ptr)
{
	uint32_t value;
	std::memcpy(&value, ptr, sizeof(value));
	return value;
}

bool get_shader_bindings_from_bytecode(const void* data, size_t size, ShaderBindings* out)
{
	if (!data || !out || size < 32)
		return false;

	const uint8_t* p = static_cast<const uint8_t*>(data);
	if (read_u32(p) != MAKEFOURCC('D', 'X', 'B', 'C'))
		return false;

	const uint32_t num_chunks = read_u32(p + 0x1C);
	if (num_chunks > (size - 0x20) / sizeof(uint32_t))
		return false;

	for (uint32_t i = 0; i < num_chunks; ++i)
	{
		const uint32_t offset = read_u32(p + 0x20 + i * sizeof(uint32_t));

		// A chunk table entry pointing outside the container makes the DXBC invalid.
		if (offset > size || size - offset < 8)
			return false;

		// Each DXBC chunk starts with a FourCC and payload size.
		const uint8_t* chunk = p + offset;
		const uint32_t fourcc = read_u32(chunk + 0);
		if (fourcc != MAKEFOURCC('S', 'H', 'D', 'R') &&
			fourcc != MAKEFOURCC('S', 'H', 'E', 'X'))
			continue;

		// The chunk payload must fit entirely within the DXBC container.
		const uint32_t chunk_size = read_u32(chunk + 4);
		if (chunk_size < 8 || chunk_size > size - offset - 8)
			return false;

		const uint32_t version = read_u32(chunk + 8);
		const uint32_t major = DECODE_D3D10_SB_TOKENIZED_PROGRAM_MAJOR_VERSION(version);
		const uint32_t minor = DECODE_D3D10_SB_TOKENIZED_PROGRAM_MINOR_VERSION(version);

		// This parser handles SM4.x and SM5.0 tokenized shader bytecode.
		if (major != 4 && !(major == 5 && minor == 0))
			return false;

		const uint32_t dword_count = read_u32(chunk + 12);
		const size_t token_bytes = static_cast<size_t>(dword_count) * sizeof(uint32_t);
		if (dword_count < 2 || token_bytes > chunk_size)
			return false;

		// The first two DWORDs are the version and token count.
		// The remaining DWORDs contain tokenized instructions and custom-data blocks.
		const uint8_t* tokens = chunk + 16;
		uint32_t remaining = dword_count - 2;

		while (remaining)
		{
			const uint32_t token = read_u32(tokens);
			const D3D10_SB_OPCODE_TYPE op = DECODE_D3D10_SB_OPCODE_TYPE(token);

			// Custom-data block: its length is stored in the second DWORD.
			if (op == D3D10_SB_OPCODE_CUSTOMDATA)
			{
				if (remaining < 2)
					return false;

				const uint32_t length = read_u32(tokens + sizeof(uint32_t));
				if (length < 2 || length > remaining)
					return false;

				tokens += length * sizeof(uint32_t);
				remaining -= length;
				continue;
			}

			const uint32_t length = DECODE_D3D10_SB_TOKENIZED_INSTRUCTION_LENGTH(token);

			if (!length || length > remaining)
				return false;
			
			const uint8_t* end = tokens + length * sizeof(uint32_t);

			switch (op)
			{
			case D3D10_SB_OPCODE_DCL_RESOURCE:
			{
				// dcl_resource_texture2d t0
				//   slot = 0, type = TYPED, dimension = D3D_SRV_DIMENSION_TEXTURE2D

				// DWORD 0: opcode
				// DWORD 1: resource operand
				// DWORD 2: slot
				// DWORD 3: return type
				if (length < 4)
					return false;

				const uint32_t resource = read_u32(tokens + 4);
				const uint32_t slot = read_u32(tokens + 8);

				if (DECODE_D3D10_SB_OPERAND_TYPE(resource) == D3D10_SB_OPERAND_TYPE_RESOURCE &&
					DECODE_D3D10_SB_OPERAND_INDEX_DIMENSION(resource) == D3D10_SB_OPERAND_INDEX_1D &&
					DECODE_D3D10_SB_OPERAND_INDEX_REPRESENTATION(resource, 0) == D3D10_SB_OPERAND_INDEX_IMMEDIATE32)
				{
					if (slot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
					{
						auto& r = out->resources[slot];
						r.type = ShaderResourceType::TYPED;
						r.dimension = dxbc_dimension_to_srv(DECODE_D3D10_SB_RESOURCE_DIMENSION(token));
						r.stride = 0;
						out->resource_slots.include(slot);
						//LogInfo("DCL SRV TYPED slot=%u\n", slot);
					}
				}
				break;
			}

			case D3D11_SB_OPCODE_DCL_RESOURCE_RAW:
			{
				// dcl_resource_raw t0
				//   slot = 1, type = RAW, stride = 0, dimension = D3D_SRV_DIMENSION_BUFFEREX

				// DWORD 0: opcode
				// DWORD 1: resource operand
				// DWORD 2: slot
				if (length < 3)
					return false;

				const uint32_t resource = read_u32(tokens + 4);
				const uint32_t slot = read_u32(tokens + 8);

				if (DECODE_D3D10_SB_OPERAND_TYPE(resource) == D3D10_SB_OPERAND_TYPE_RESOURCE &&
					DECODE_D3D10_SB_OPERAND_INDEX_DIMENSION(resource) == D3D10_SB_OPERAND_INDEX_1D &&
					DECODE_D3D10_SB_OPERAND_INDEX_REPRESENTATION(resource, 0) == D3D10_SB_OPERAND_INDEX_IMMEDIATE32)
				{
					if (slot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
					{
						auto& r = out->resources[slot];
						r.type = ShaderResourceType::RAW;
						r.dimension = D3D_SRV_DIMENSION_BUFFEREX;
						r.stride = 0;
						out->resource_slots.include(slot);
						//LogInfo("DCL SRV RAW slot=%u\n", slot);
					}
				}
				break;
			}

			case D3D11_SB_OPCODE_DCL_RESOURCE_STRUCTURED:
			{
				// dcl_resource_structured t0, 16
				//    slot = 2, stride = 16, type = STRUCTURED, dimension = D3D_SRV_DIMENSION_BUFFER

				// DWORD 0: opcode
				// DWORD 1: resource operand
				// DWORD 2: slot
				// DWORD 3: stride
				if (length < 4)
					return false;

				const uint32_t resource = read_u32(tokens + 4);
				const uint32_t slot = read_u32(tokens + 8);
				const uint32_t stride = read_u32(tokens + 12);

				if (DECODE_D3D10_SB_OPERAND_TYPE(resource) == D3D10_SB_OPERAND_TYPE_RESOURCE &&
					DECODE_D3D10_SB_OPERAND_INDEX_DIMENSION(resource) == D3D10_SB_OPERAND_INDEX_1D &&
					DECODE_D3D10_SB_OPERAND_INDEX_REPRESENTATION(resource, 0) == D3D10_SB_OPERAND_INDEX_IMMEDIATE32)
				{
					if (slot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
					{
						auto& r = out->resources[slot];
						r.type = ShaderResourceType::STRUCTURED;
						r.dimension = D3D_SRV_DIMENSION_BUFFER;
						r.stride = stride;
						out->resource_slots.include(slot);
						//LogInfo("DCL SRV STRUCTURED slot=%u, stride=%u\n", slot, stride);
					}
				}
				break;
			}

			case D3D10_SB_OPCODE_DCL_CONSTANT_BUFFER:
			{
				// dcl_constantbuffer cb0[4], immediateIndexed
				//   slot = 0, size = 4, type = IMMEDIATE_INDEXED
				// dcl_constantbuffer cb1[16], dynamicIndexed
				//   slot = 1, size = 16, type = DYNAMIC_INDEXED

				// DWORD 0: opcode
				// DWORD 1: CB operand
				// DWORD 2: slot
				// DWORD 3: size
				if (length < 4)
					return false;

				const uint32_t cb = read_u32(tokens + 4);
				const uint32_t slot = read_u32(tokens + 8);
				const uint32_t cb_size = read_u32(tokens + 12);

				if (DECODE_D3D10_SB_OPERAND_TYPE(cb) == D3D10_SB_OPERAND_TYPE_CONSTANT_BUFFER &&
					DECODE_D3D10_SB_OPERAND_INDEX_DIMENSION(cb) == D3D10_SB_OPERAND_INDEX_2D &&
					DECODE_D3D10_SB_OPERAND_INDEX_REPRESENTATION(cb, 0) == D3D10_SB_OPERAND_INDEX_IMMEDIATE32 &&
					DECODE_D3D10_SB_OPERAND_INDEX_REPRESENTATION(cb, 1) == D3D10_SB_OPERAND_INDEX_IMMEDIATE32)
				{
					if (slot < D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT)
					{
						auto& cb = out->constant_buffers[slot];
						cb.size = cb_size;
						cb.type = DECODE_D3D10_SB_CONSTANT_BUFFER_ACCESS_PATTERN(token) ==
							D3D10_SB_CONSTANT_BUFFER_DYNAMIC_INDEXED
							? ShaderConstantBufferType::DYNAMIC_INDEXED
							: ShaderConstantBufferType::IMMEDIATE_INDEXED;
						out->constant_buffer_slots.include(slot);
						//LogInfo("DCL CB slot=%u, size=%u, dynamic=%d\n", slot, cb_size, cb.type == ShaderConstantBufferType::DYNAMIC_INDEXED);
					}
				}
				break;
			}

			default:
				break;
			}

			tokens = end;
			remaining -= length;
		}

		return true;
	}

	return false;
}

namespace {
	const size_t JIT_STACK_START_SIZE = 32 * 1024;
	const size_t JIT_STACK_MAX_SIZE = 1024 * 1024;

	// Owns the match context and JIT stack of one thread.
	// get() is null when either allocation failed, which selects PCRE2's default stack:
	class ThreadJitStack {
	public:
		ThreadJitStack()
		{
			stack = pcre2_jit_stack_create(JIT_STACK_START_SIZE, JIT_STACK_MAX_SIZE, nullptr);
			context = pcre2_match_context_create(nullptr);

			if (stack && context) {
				pcre2_jit_stack_assign(context, nullptr, stack);
				return;
			}

			warn_allocation_failed_once();
			release();
		}

		~ThreadJitStack() { release(); }

		ThreadJitStack(const ThreadJitStack &) = delete;
		ThreadJitStack &operator=(const ThreadJitStack &) = delete;

		pcre2_match_context *get() const { return context; }

	private:
		pcre2_jit_stack *stack = nullptr;
		pcre2_match_context *context = nullptr;

		void release()
		{
			// The context refers to the stack, so it goes first:
			pcre2_match_context_free(context);
			pcre2_jit_stack_free(stack);
			context = nullptr;
			stack = nullptr;
		}

		static void warn_allocation_failed_once()
		{
			static std::atomic<bool> warned{ false };

			if (!warned.exchange(true))
				LogWarning("  WARNING: could not allocate a PCRE2 JIT stack, using the default 32K one\n");
		}
	};

	pcre2_match_context *thread_jit_match_context()
	{
		thread_local const ThreadJitStack context;

		return context.get();
	}
}

int shader_regex_match(const pcre2_code *code, const PCRE2_SPTR subject, const PCRE2_SIZE length, pcre2_match_data *match_data)
{
	pcre2_match_context *context = thread_jit_match_context();
	int rc = pcre2_match(code, subject, length, 0, 0, match_data, context);

	if (rc == PCRE2_ERROR_JIT_STACKLIMIT)
		rc = pcre2_match(code, subject, length, 0, PCRE2_NO_JIT, match_data, context);

	return rc;
}

int shader_regex_substitute(const pcre2_code *code, const PCRE2_SPTR subject, const PCRE2_SIZE length, const uint32_t options,
		pcre2_match_data *match_data, const PCRE2_SPTR replacement, const PCRE2_SIZE replacement_length,
		PCRE2_UCHAR *output, PCRE2_SIZE *output_length)
{
	pcre2_match_context *context = thread_jit_match_context();
	const PCRE2_SIZE capacity = *output_length;
	int rc = pcre2_substitute(code, subject, length, 0, options, match_data, context,
			replacement, replacement_length, output, output_length);

	if (rc == PCRE2_ERROR_JIT_STACKLIMIT) {
		// A failed call may have overwritten the length:
		*output_length = capacity;
		rc = pcre2_substitute(code, subject, length, 0, options | PCRE2_NO_JIT, match_data, context,
				replacement, replacement_length, output, output_length);
	}

	return rc;
}

ShaderRegexGroups shader_regex_groups;
std::vector<ShaderRegexGroup*> shader_regex_group_index;
uint32_t shader_regex_hash;

namespace {
	struct CompiledRegexCacheEntry {
		std::shared_ptr<pcre2_code> code;
		uint64_t last_used_reload = 0;
	};
	std::map<std::string, CompiledRegexCacheEntry> compiled_regex_cache;
	uint64_t regex_cache_reload = 0;
	const uint32_t regex_compile_options = PCRE2_CASELESS | PCRE2_MULTILINE;
}

void begin_shader_regex_compile_cache_reload()
{
	++regex_cache_reload;
}

void finish_shader_regex_compile_cache_reload()
{
	for (auto entry = compiled_regex_cache.begin(); entry != compiled_regex_cache.end();) {
		if (entry->second.last_used_reload != regex_cache_reload)
			entry = compiled_regex_cache.erase(entry);
		else
			++entry;
	}
}

static void log_pcre2_error_nonl(int err, const char *fmt, ...)
{
	PCRE2_UCHAR buf[120]; // doco says "120 code units is ample"
	va_list ap;

	pcre2_get_error_message(err, buf, sizeof(buf));

	va_start(ap, fmt);
	vLogWarning(fmt, ap);
	va_end(ap);

	LogWarning(": %s\n", buf);
}

// The std::string-only text transforms (get_shader_model, find_dcl_end,
// insert_declarations, find_dcl_temps, get_dcl_temps,
// update_dcl_temps) moved to Core/ShaderText.h,
// which ShaderRegex.h now includes.
// The LogInfo lines the originals printed are dropped there
// (they described parse-time state the portable header must not reach for).
using xxmi::core::find_dcl_end;
using xxmi::core::find_dcl_temps;
using xxmi::core::get_dcl_temps;
using xxmi::core::insert_declarations;
using xxmi::core::record_shader_regex_outcome;
using xxmi::core::ShaderRegexOutcome;
using xxmi::core::update_dcl_temps;

ShaderRegexPattern::ShaderRegexPattern() :
	do_replace(false)
{
}

bool ShaderRegexPattern::compile(std::string *pattern)
{
	uint32_t name_table_entry_size;
	uint32_t name_table_count;
	uint32_t i;
	PCRE2_SPTR name_table;
	PCRE2_SIZE err_off;
	int err;

	// CASELESS is for compatibility with d3dcompiler_46 & 47 without
	// having to always remember to account for the dcl_constantbuffer
	// differences:
	const auto cached = compiled_regex_cache.find(*pattern);

	if (cached != compiled_regex_cache.end()) {
		regex = cached->second.code;
		cached->second.last_used_reload = regex_cache_reload;
	} else {
		pcre2_code *compiled = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern->c_str()),
				pattern->length(), // or PCRE2_ZERO_TERMINATED
				regex_compile_options,
				&err, &err_off, nullptr);

		if (!compiled) {
			log_pcre2_error_nonl(err, "  WARNING: PCRE2 regex compilation failed at offset %u", static_cast<unsigned>(err_off));

			return false;
		}

		regex = std::shared_ptr<pcre2_code>(compiled, pcre2_code_free);

		// COMPLETE enables JIT for the matching mode used by pcre2_match.
		// JIT failure is non-fatal: pcre2_match can use the interpreter.
		// Check whether pcre2 was built with JIT support and whether this pattern was JIT-compiled (JITSIZE non-zero),
		// as there is no per-match signal without a JIT callback + stack:
		pcre2_jit_compile(regex.get(), PCRE2_JIT_COMPLETE);

		uint32_t jit_supported = 0;
		uint32_t jitsize = 0;

		if (pcre2_config(PCRE2_CONFIG_JIT, &jit_supported) == 0 && jit_supported &&
				pcre2_pattern_info(regex.get(), PCRE2_INFO_JITSIZE, &jitsize) == 0 &&
				jitsize != 0)
			LogInfo("  PCRE2 JIT compiled (%u bytes), matches will use JIT code\n", jitsize);
		else
			LogInfo("  PCRE2 JIT not used for this pattern, falling back to interpreter\n");

		compiled_regex_cache[*pattern] = { regex, regex_cache_reload };
	}

	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMECOUNT, &name_table_count);
	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMEENTRYSIZE, &name_table_entry_size);
	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMETABLE, &name_table);

	static_assert(PCRE2_CODE_UNIT_WIDTH == 8, "Need to fix name table parsing for non-8bit pcre2");

	for (i = 0; i < name_table_count; i++)
		named_capture_groups.insert(std::string(reinterpret_cast<const char*>(name_table + name_table_entry_size*i + 2)));

	return true;
}

bool ShaderRegexPattern::named_group_overlaps(ShaderRegexTemps &other_set) const
{
	ShaderRegexTemps intersection;

	// C++ why you be so verbose?
	std::set_intersection(
				named_capture_groups.begin(),
				named_capture_groups.end(),
				other_set.begin(),
				other_set.end(),
				std::inserter(intersection, intersection.begin()));

	return intersection.size() != 0;
}

ShaderRegexOutcome ShaderRegexPattern::matches(std::string *asm_text) const
{
	pcre2_match_data *match_data = nullptr;
	ShaderRegexOutcome outcome = ShaderRegexOutcome::NoMatch;
	int rc;

	match_data = pcre2_match_data_create_from_pattern(regex.get(), nullptr);

	// Uses the compiled JIT code when this matching mode is supported and otherwise falls back to the interpreter.
	rc = shader_regex_match(regex.get(), reinterpret_cast<PCRE2_SPTR>(asm_text->c_str()), asm_text->length(), match_data);
	if (rc == PCRE2_ERROR_NOMATCH)
		goto out_free;
	if (rc < 0) {
		log_pcre2_error_nonl(rc, "  WARNING: regex match error");
		outcome = ShaderRegexOutcome::Error;
		goto out_free;
	}

	outcome = ShaderRegexOutcome::Matched;

out_free:
	pcre2_match_data_free(match_data);
	return outcome;
}

static void replacement_search_and_replace(std::string &str, const std::string *search, const std::string *replace)
{
	size_t pos;

	for (pos = str.find(*search); pos != std::string::npos; pos = str.find(*search, pos + 1)) {
		if (pos > 0 && (str[pos-1] == '$' || str[pos-1] == '\\'))
			continue;

		str.replace(pos, search->length(), *replace);
	}
}

static void substitute_temp_regs(std::string &replacement, const ShaderRegexTemps *temp_regs, const unsigned dcl_temps)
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

ShaderRegexOutcome ShaderRegexPattern::patch(std::string *asm_text, const ShaderRegexTemps *temp_regs, const unsigned dcl_temps) const
{
	pcre2_match_data *match_data = nullptr;
	PCRE2_SIZE est_size, output_size;
	std::string replace_copy;
	PCRE2_UCHAR *buf = nullptr;
	ShaderRegexOutcome outcome = ShaderRegexOutcome::NoMatch;
	uint32_t options;
	int rc;

	static_assert(PCRE2_CODE_UNIT_WIDTH == 8, "Need to fix output buffer allocation for non-8bit pcre2");

	// We operate on a copy of the replace string so that future shaders
	// don't get our temporary register numbers:
	replace_copy = replace;
	substitute_temp_regs(replace_copy, temp_regs, dcl_temps);

	// TODO: Allow named capture groups from other patterns in the same
	// regex group to be substituted in, and provide some simple arithmetic
	// operators to e.g. allow a constant buffer byte offset to be divided
	// by 16 to get the constant buffer index and vice versa

	// At a minimum we want \n to be translated in the replace string,
	// which needs extended substitution processing to be enabled:
	options = PCRE2_SUBSTITUTE_EXTENDED;

	match_data = pcre2_match_data_create_from_pattern(regex.get(), nullptr);

	output_size = est_size = asm_text->length() + replace_copy.length() + 1024;
	buf = new PCRE2_UCHAR[output_size];
	rc = shader_regex_substitute(regex.get(),
			reinterpret_cast<PCRE2_SPTR>(asm_text->c_str()), asm_text->length(),
			options | PCRE2_SUBSTITUTE_OVERFLOW_LENGTH,
			match_data,
			reinterpret_cast<PCRE2_SPTR>(replace_copy.c_str()), replace_copy.length(),
			buf, &output_size);

	if (rc == PCRE2_ERROR_NOMEMORY) {
		LogWarning("  NOTICE: regex replace requires a %u byte buffer\n", static_cast<unsigned>(output_size));
		LogWarning("  NOTICE: We underestimated by %u bytes and have to start over\n", static_cast<unsigned>(output_size - est_size));
		LogWarning("  NOTICE: What kind of crazy are you doing to get down this code path?\n");
		LogWarning("  NOTICE: You didn't inject a matrix inverse or two in assembly did you?\n");
		LogWarning("  NOTICE: Once more, with passion!\n");

		delete [] buf;
		buf = new PCRE2_UCHAR[output_size];

		rc = shader_regex_substitute(regex.get(),
				reinterpret_cast<PCRE2_SPTR>(asm_text->c_str()), asm_text->length(),
				options, // No PCRE2_SUBSTITUTE_OVERFLOW_LENGTH this time
				match_data,
				reinterpret_cast<PCRE2_SPTR>(replace_copy.c_str()), replace_copy.length(),
				buf, &output_size);
	}

	if (rc == 0)
		goto out_free;
	if (rc < 0) {
		log_pcre2_error_nonl(rc, "  WARNING: regex replace error");
		outcome = ShaderRegexOutcome::Error;
		goto out_free;
	}

	*asm_text = reinterpret_cast<char*>(buf);
	outcome = ShaderRegexOutcome::Matched;

out_free:
	pcre2_match_data_free(match_data);
	delete [] buf;

	return outcome;
}

ShaderRegexOutcome ShaderRegexRule::apply_regex_patterns(std::string *asm_text, bool *patch) const
{
	ShaderRegexPatterns::const_iterator i;
	const ShaderRegexPattern *pattern;
	ShaderRegexOutcome outcome;
	unsigned dcl_temps = 0;

	// The rule matches by default so that if there are no patterns we can still apply the command list.
	// Patch defaults to false because we don't want to waste time re-assembling the shader if we didn't change it.
	*patch = false;

	if (!temp_regs.empty())
		dcl_temps = get_dcl_temps(asm_text);

	for (i = patterns.begin(); i != patterns.end(); i++) {
		pattern = &i->second;

		if (pattern->do_replace) {
			outcome = pattern->patch(asm_text, &temp_regs, dcl_temps);
			*patch = outcome == ShaderRegexOutcome::Matched;
		} else {
			outcome = pattern->matches(asm_text);
		}

		if (outcome != ShaderRegexOutcome::Matched) {
			*patch = false;
			return outcome;
		}
	}

	// Only update dcl_temps if we are patching:
	if (*patch && !temp_regs.empty())
		*patch = update_dcl_temps(asm_text, dcl_temps + temp_regs.size());

	// But we can update declarations even if we aren't doing a regex
	// replace in some cases, so long as the patterns all matched (e.g.
	// globally disable the driver stereo cb):
	if (!declarations.empty())
		*patch = insert_declarations(asm_text, &declarations) || *patch;

	return ShaderRegexOutcome::Matched;
}

void ShaderRegexGroup::link_command_lists_and_filter_index(UINT64 shader_hash)
{
	ShaderOverride *shader_override = nullptr;
	wstring ini_section, ini_line;
	CommandList::Commands::reverse_iterator i;

	// Only link the command lists if we have something in ours to link in,
	// because this will create ShaderOverride sections for shaders that
	// don't already have one, adding more work in the draw calls.

	if (command_list.noop() && post_command_list.noop() && filter_index == FLT_MAX)
		return;

	const size_t override_count = G->shaders_d3d11.mShaderOverrideMap.size();
	shader_override = &G->shaders_d3d11.mShaderOverrideMap[shader_hash];
	if (G->shaders_d3d11.mShaderOverrideMap.size() != override_count)
		G->shaders_d3d11.shader_override_generation++;

	// Initialise the ShaderOverride's command lists if they aren't already:
	if (shader_override->command_list.ini_section.empty()) {
		ini_section = command_list.ini_section + L".Match";
		shader_override->command_list.ini_section = ini_section;
		shader_override->post_command_list.ini_section = ini_section;
		shader_override->post_command_list.post = true;
	}

	// Set the filter index for partner filtering:
	if (shader_override->filter_index == FLT_MAX)
		shader_override->filter_index = filter_index;

	// If we have previously linked a command list (on any matched shader)
	// we will reuse the link command here, after checking that this
	// matched shader has not already been linked. Avoids the command lists
	// growing endlessly and eventually killing performance.
	if (link) {
		for (i = shader_override->command_list.commands.rbegin();
		         i != shader_override->command_list.commands.rend(); i++) {
			if (*i == link)
				return;
		}
		shader_override->command_list.commands.push_back(link);
		if (post_link)
			shader_override->post_command_list.commands.push_back(post_link);
		return;
	} else if (post_link) {
		for (i = shader_override->post_command_list.commands.rbegin();
		         i != shader_override->post_command_list.commands.rend(); i++) {
			if (*i == post_link)
				return;
		}
		shader_override->post_command_list.commands.push_back(post_link);
		return;
	}

	// This is the first shader this pattern has matched. Create a new
	// RunLinkedCommandList command and link it up:
	ini_line = L"[" + command_list.ini_section + L".Match] run = linked command list";

	if (!command_list.noop())
		link = LinkCommandLists(&shader_override->command_list, &command_list, &ini_line);

	if (!post_command_list.noop())
		post_link = LinkCommandLists(&shader_override->post_command_list, &post_command_list, &ini_line);
}

bool get_shader_model_from_bytecode(const void* data, size_t size, std::string* out_model)
{
	if (!data || size < 32 || !out_model)
		return false;

	const uint8_t* buffer = static_cast<const uint8_t*>(data);

	// Validate DXBC header
	if (memcmp(buffer, "DXBC", 4) != 0)
		return false;

	const uint8_t* ptr = buffer + 4 + 16; // Skip FOURCC + hash

	// Read header fields
	if (ptr + 12 > buffer + size)
		return false;

	uint32_t one, totalSize, numChunks;
	memcpy(&one, ptr, 4); ptr += 4;
	memcpy(&totalSize, ptr, 4); ptr += 4;
	memcpy(&numChunks, ptr, 4); ptr += 4;

	if (numChunks == 0)
		return false;

	// Validate chunk table bounds
	if (ptr + numChunks * sizeof(uint32_t) > buffer + size)
		return false;

	const uint32_t* chunkOffsets = reinterpret_cast<const uint32_t*>(ptr);

	// Iterate chunks backwards (same as disassembler)
	for (int32_t i = static_cast<int32_t>(numChunks) - 1; i >= 0; --i)
	{
		const uint32_t offset = chunkOffsets[i];

		if (static_cast<size_t>(offset) + 12 > size)
			continue;

		const uint8_t* chunk = buffer + offset;

		// Look for shader code chunk
		if (memcmp(chunk, "SHEX", 4) != 0 && memcmp(chunk, "SHDR", 4) != 0)
			continue;

		// Version token is at +8
		uint32_t versionToken;
		memcpy(&versionToken, chunk + 8, 4);

		const uint32_t type = (versionToken >> 16) & 0xFFFF;
		const uint32_t major = (versionToken >> 4) & 0xF;
		const uint32_t minor = (versionToken >> 0) & 0xF;

		// Map the DXBC version token's type field to the stage table;
		// unknown types fall back to the table's "xx" row, as before:
		const char* prefix = xxmi::core::shader_stage_info_at(xxmi::core::shader_stage_from_dxbc_type(type)).model_prefix;

		char buf[16];
		snprintf(buf, sizeof(buf), "%s_%u_%u", prefix, major, minor);

		*out_model = buf;
		return true;
	}

	return false;
}

// Process groups that do not have patches to apply. Those can be handled without disassembly.
void link_shader_regex_groups_without_patterns(const wchar_t* shader_type, const std::string* shader_model, UINT64 hash, bool* decompilation_required)
{
	ShaderRegexGroups::iterator i;
	vector<uint32_t> match_ids;
	vector<ShaderRegexGroup*> match_groups;
	uint32_t j;

	for (i = shader_regex_groups.begin(), j = 0; i != shader_regex_groups.end(); i++, j++) {
		ShaderRegexGroup* group = &i->second;

		// Skip group without matching shader model.
		if (!group->shader_models.count(*shader_model)) {
			continue;
		}

		// Skip group with patterns. Those ones need txt to match.
		if (!group->patterns.empty()) {
			if (decompilation_required)
				*decompilation_required = true;
			continue;
		}

		match_ids.push_back(j);
		match_groups.push_back(group);

		LogDebug("ShaderRegex (no pattern): %S %016I64x matches [%S]\n", shader_type, hash, group->ini_section.c_str());
	}

	// If no ShaderRegEx requires decompilation, link CommandLists and update shader cache here instead of `apply_shader_regex_groups`. 
	if (decompilation_required && !*decompilation_required) {
		// Enable CommandList sections execution for this group.
		for (ShaderRegexGroup* group : match_groups) {
			group->link_command_lists_and_filter_index(hash);
		}
		// We save the cache metadata even if we didn't match anything. That
		// way we can skip checking for a match next time when we know there
		// won't be any. This only saves the metadata - the caller will use
		// save_shader_regex_cache_bin to save the assembled binary.
		save_shader_regex_cache_meta(hash, shader_type, &match_ids, false, nullptr, nullptr);
	}
}

// Matches and patches asm_text with one rule, for both the groups and the snapshot of them.
// An Error outcome applies nothing, like NoMatch, but tells the caller not to cache the shader.
static ShaderRegexOutcome match_shader_regex_rule(const ShaderRegexRule &rule, std::string *asm_text, const std::string &shader_model,
		const UINT64 hash, std::wstring *tagline, bool *patched)
{
	ShaderRegexOutcome outcome;
	bool patch;

	// Skip group without matching shader model.
	if (!rule.shader_models.count(shader_model))
		return ShaderRegexOutcome::NoMatch;

	// Match/patch only ShaderRegEx with Pattern.
	if (rule.patterns.empty())
		return ShaderRegexOutcome::Matched;

	// Run patch.
	outcome = rule.apply_regex_patterns(asm_text, &patch);
	if (outcome != ShaderRegexOutcome::Matched)
		return outcome;

	LogDebug("ShaderRegex: %s %016I64x matches [%S]\n", shader_model.c_str(), hash, rule.ini_section.c_str());
	*patched = *patched || patch;

	// Append section to patch sequence.
	if (patch && tagline)
		tagline->append(std::wstring(L"[") + rule.ini_section + std::wstring(L"]"));

	return ShaderRegexOutcome::Matched;
}

void log_shader_regex_not_cached(const UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline)
{
	LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: patch not cached because of the parse errors\n", hash, shader_type, tagline.c_str());
}

void log_shader_regex_error_not_cached(const UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline)
{
	LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: shader not cached because a regex failed with an error\n", hash, shader_type, tagline.c_str());
}

void log_shader_regex_create_failed(const UINT64 hash, const wchar_t *shader_type, const HRESULT hr)
{
	LogOverlayW(LOG_WARNING, L"Creating ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n", hash, shader_type, hr);
}

void save_shader_regex_outcome(const UINT64 hash, const wchar_t *shader_type, const bool had_error, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline)
{
	if (had_error)
		log_shader_regex_error_not_cached(hash, shader_type, *tagline);
	else
		save_shader_regex_cache_meta(hash, shader_type, match_ids, patched, asm_text, tagline);
}

bool apply_shader_regex_groups(std::string *asm_text, const wchar_t *shader_type, const std::string *shader_model, const UINT64 hash, std::wstring *tagline, const bool cache_result, bool *had_error_out)
{
	ShaderRegexGroups::iterator i;
	ShaderRegexGroup *group;
	ShaderRegexOutcome outcome;
	bool patched = false;
	bool had_error = false;
	vector<uint32_t> match_ids;
	uint32_t j;

	for (i = shader_regex_groups.begin(), j = 0; i != shader_regex_groups.end(); i++, j++) {
		group = &i->second;

		outcome = match_shader_regex_rule(*group, asm_text, *shader_model, hash, tagline, &patched);
		record_shader_regex_outcome(&match_ids, &had_error, j, outcome);
		if (outcome != ShaderRegexOutcome::Matched)
			continue;

		// Enable CommandList sections execution for this group.
		group->link_command_lists_and_filter_index(hash);
	}

	if (had_error_out)
		*had_error_out = had_error;

	// We save the cache metadata even if we didn't match anything. That
	// way we can skip checking for a match next time when we know there
	// won't be any. This only saves the metadata - the caller will use
	// save_shader_regex_cache_bin to save the assembled binary.
	//
	// Skipped for the hunting/dump path, which works from its own disassembly of the original shader rather than this analysis.
	//
	// A regex error is no verdict: caching it would leave the shader unpatched on every later launch.
	if (cache_result)
		save_shader_regex_outcome(hash, shader_type, had_error, &match_ids, patched, asm_text, tagline);

	return patched;
}

ShaderRegexMatches match_shader_regex_rules(const ShaderRegexRules &rules, std::string *asm_text,
		const std::string &shader_model, const UINT64 hash)
{
	ShaderRegexMatches matches;
	uint32_t j = 0;

	for (const ShaderRegexRule &rule : rules.groups) {
		record_shader_regex_outcome(&matches.match_ids, &matches.had_error, j,
				match_shader_regex_rule(rule, asm_text, shader_model, hash, &matches.tagline, &matches.patched));
		j++;
	}

	return matches;
}

void link_shader_regex_matches(const std::vector<uint32_t> &match_ids, const UINT64 hash)
{
	for (const uint32_t match_id : match_ids)
		shader_regex_group_index[match_id]->link_command_lists_and_filter_index(hash);
}

namespace {
	// Guarded by G->locks.mCriticalSection: readers hold it and a reload publishes under it.
	std::shared_ptr<const ShaderRegexRules> published_rules;
	uint64_t published_rules_serial = 0;
}

std::shared_ptr<const ShaderRegexRules> shader_regex_rules_snapshot()
{
	return published_rules;
}

void publish_shader_regex_rules()
{
	auto rules = std::make_shared<ShaderRegexRules>();

	rules->serial = ++published_rules_serial;
	rules->groups.reserve(shader_regex_groups.size());
	for (const auto &group : shader_regex_groups)
		rules->groups.push_back(group.second);

	published_rules = std::move(rules);
}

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
	for (const auto &parse_error : parse_errors)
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
	const HRESULT hr = input.create_shader(input.device.Get(), result->bytecode.data(), result->bytecode.size(),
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
