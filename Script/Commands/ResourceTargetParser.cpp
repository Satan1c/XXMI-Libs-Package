#include "ResourceTargetParse.h"

#include <climits>
#include <cwchar>
#include <string>

#include "../Expressions/ExpressionParser.h"
#include "ExpressionParse.h"
#include "FilterTargetParse.h"
#include "SectionLookup.h"

using std::wstring;

namespace xxmi {

namespace {

constexpr bool is_shader_resource(wchar_t shader_type)
{
	switch (shader_type) {
		case L'v': case L'h': case L'd': case L'g': case L'p': case L'c':
			return true;
		default:
			return false;
	}
}

constexpr bool token_equals(const wchar_t *str, size_t len, const wchar_t *token, size_t token_len)
{
	return len == token_len && wmemcmp(str, token, token_len) == 0;
}

// Reads "<prefix><number>" over the whole token the way swscanf_s("%u%n") did,
// so that the number may carry leading whitespace or a sign.
bool match_prefixed_number(const wchar_t *text, size_t length, const wchar_t *prefix, size_t prefix_len, unsigned *number)
{
	if (wcsncmp(text, prefix, prefix_len) != 0)
		return false;

	const wchar_t *digits = text + prefix_len;
	wchar_t *end = nullptr;
	unsigned long long value = wcstoull(digits, &end, 10);

	if (end == digits || end != text + length || value > UINT_MAX)
		return false;

	*number = static_cast<unsigned>(value);
	return true;
}

class ResourceTargetParser {
public:
	ResourceTargetParser(ParsedResourceTarget &out, const wstring *ini_namespace, VariableScope *scope,
			ParseEnvironment &environment) :
		m_out(out),
		m_spec(out.spec),
		m_ini_namespace(ini_namespace),
		m_scope(scope),
		m_environment(environment)
	{
	}

	bool Parse(const wchar_t *target, bool is_source, bool allow_custom, bool allow_range);

private:
	ParsedResourceTarget &m_out;
	ResourceTargetSpec &m_spec;
	const wstring *m_ini_namespace;
	VariableScope *m_scope;
	ParseEnvironment &m_environment;

	bool Accept(IniParserResult ret, bool allow_range);
	IniParserResult ParsePrefix(const wchar_t *&target, size_t &length);
	IniParserResult ParseMember(const wchar_t *&target, size_t &length, wstring &temp_target);
	IniParserResult ParseCustomResource(const wchar_t *&target, size_t length);
	IniParserResult ParsePool(const wchar_t *&target, size_t length, bool is_source);
	IniParserResult ParseStaticPoolIndex(const wstring &index_text, bool is_source);
	IniParserResult ParseDynamicPoolIndex(const wstring &index_text);
	bool ParseRangeBounds(const wstring &text, size_t colon);
	IniParserResult ParseSlotExpression(const wchar_t *text, size_t length);
	IniParserResult ParsePipelineSlot(const wchar_t *&target, size_t length, bool is_source);
};

bool ResourceTargetParser::Parse(const wchar_t *target, bool is_source, bool allow_custom, bool allow_range)
{
	if (!target)
		return false;

	IniParserResult ret;
	size_t length = wcslen(target);
	wstring temp_target;

	if (length < 2)
		return false;

	if (allow_custom)
	{
		// Consume an optional target prefix (`@` or `#` or `$`).
		ret = ParsePrefix(target, length);
		if (ret == IniParserResult::SYNTAX_ERROR)
			return false;

		// Parse pool variable early.
		if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
		{
			// Parse pool variable (e.g. `$PoolFoo[0]`).
			ret = ParsePool(target, length, is_source);
			return Accept(ret, allow_range);
		}

		// Consume an optional resource member suffix (e.g. `->HashRegion(0, 16)` or `->Length`).
		ret = ParseMember(target, length, temp_target);
		if (ret == IniParserResult::SYNTAX_ERROR)
			return false;

		// Parse the remainder as a custom resource (e.g. `ResourceFoo`).
		ret = ParseCustomResource(target, length);
		if (ret != IniParserResult::TOKEN_NOT_FOUND)
			return Accept(ret, allow_range);

		// Parse the remainder as a resource pool (e.g. `PoolFoo`).
		ret = ParsePool(target, length, is_source);
		if (ret != IniParserResult::TOKEN_NOT_FOUND)
			return Accept(ret, allow_range);
	}

	// Parse the remainder as a pipeline slot (e.g. `vb0`, `this`, `null`).
	ret = ParsePipelineSlot(target, length, is_source);
	if (ret != IniParserResult::TOKEN_NOT_FOUND)
		return Accept(ret, allow_range);

	return false;
}

// Every ->HashRegion() and ->SpatialHash() operand is parsed through here,
// so noting them covers every command list and expression without walking them.
bool ResourceTargetParser::Accept(IniParserResult ret, bool allow_range)
{
	if (ret != IniParserResult::TOKEN_FOUND || (!allow_range && m_spec.IsRange()))
		return false;

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH
	 || m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_SPATIAL_HASH)
		m_environment.NoteCacheReadTarget(m_spec);

	return true;
}

IniParserResult ResourceTargetParser::ParsePrefix(const wchar_t *&target, size_t &length)
{
	switch (target[0]) {
	case L'$':
		if ((target[length - 1] == L']') && !wcsncmp(target, L"$pool", 5)) {
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::VARIABLE;
			target++;
			length--;
			return IniParserResult::TOKEN_FOUND;
		}
		[[fallthrough]];
	case L'@':
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE_IDENTITY;
		target++;
		length--;
		return IniParserResult::TOKEN_FOUND;
	case L'#':
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_INDEX;
		target++;
		length--;
		return IniParserResult::TOKEN_FOUND;
	}
	return IniParserResult::TOKEN_NOT_FOUND;
}

IniParserResult ResourceTargetParser::ParseMember(const wchar_t *&target, size_t &length, wstring &temp_target)
{
	using Member = MemberInfo<ResourceCopyTargetEvaluationMode>;

	if (length < 8 // Smallest possible match is "ib->size", so this check rejects almost everything except custom resources.
		|| !(m_spec.evaluation_mode & ResourceCopyTargetEvaluationMode::RESOURCE_MASK)) // Members are supported only for Resources.
	{
		return IniParserResult::TOKEN_NOT_FOUND;
	}

	static constexpr Member members[] = {
		{ L"->mips",           6, ResourceCopyTargetEvaluationMode::RESOURCE_MIPS },
		{ L"->size",           6, ResourceCopyTargetEvaluationMode::RESOURCE_SIZE },
		{ L"->array",          7, ResourceCopyTargetEvaluationMode::RESOURCE_ARRAY },
		{ L"->index",          7, ResourceCopyTargetEvaluationMode::POOL_INDEX },
		{ L"->width",          7, ResourceCopyTargetEvaluationMode::RESOURCE_WIDTH },
		{ L"->offset",         8, ResourceCopyTargetEvaluationMode::RESOURCE_OFFSET },
		{ L"->stride",         8, ResourceCopyTargetEvaluationMode::RESOURCE_STRIDE },
		{ L"->format",         8, ResourceCopyTargetEvaluationMode::RESOURCE_FORMAT },
		{ L"->height",         8, ResourceCopyTargetEvaluationMode::RESOURCE_HEIGHT },
		{ L"->region",         8, ResourceCopyTargetEvaluationMode::RESOURCE_REGION, {{
			MemberArgType::Unsigned, // Byte Offset
			MemberArgType::Unsigned  // Byte Size
		}} },
		{ L"->bindflags",     11, ResourceCopyTargetEvaluationMode::RESOURCE_BIND_FLAGS },
		{ L"->lastframe",     11, ResourceCopyTargetEvaluationMode::POOL_LAST_FRAME },
		{ L"->hashregion",    12, ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH, {{
			MemberArgType::Unsigned, // Byte Offset
			MemberArgType::Unsigned  // Byte Size
		}} },
		{ L"->spatialhash",   13, ResourceCopyTargetEvaluationMode::RESOURCE_SPATIAL_HASH, {{
			MemberArgType::Unsigned, // X Byte Offset
			MemberArgType::Unsigned, // Y Byte Offset
			MemberArgType::Unsigned, // Z Byte Offset
			MemberArgType::Float     // Cell Size
		}} },
		{ L"->sourcestride",  14, ResourceCopyTargetEvaluationMode::RESOURCE_SOURCE_STRIDE },
		{ L"->elementformat", 15, ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT, {{
			MemberArgType::String,  // Semantic Name
			MemberArgType::Unsigned // Semantic Index
		}} },
		{ L"->elementoffset", 15, ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET, {{
			MemberArgType::String,  // Semantic Name
			MemberArgType::Unsigned // Semantic Index
		}} },
		{ L"->hammingdistance", 17, ResourceCopyTargetEvaluationMode::RESOURCE_HAMMING_DISTANCE, {{
			MemberArgType::Filter,  // Dhash Filter
		}} },
	};

	return xxmi::ParseTargetMember(members, target, length, temp_target, m_spec.evaluation_mode, m_out.member_args,
			m_ini_namespace, m_scope, m_environment);
}

IniParserResult ResourceTargetParser::ParseCustomResource(const wchar_t *&target, size_t length)
{
	if (length < 9 || wcsncmp(target, L"resource", 8))
		return IniParserResult::TOKEN_NOT_FOUND;

	// Exit early for non-resource type evaluation modes (essentially on invalid syntax)
	if (!(m_spec.evaluation_mode & ResourceCopyTargetEvaluationMode::RESOURCE_MASK))
		return IniParserResult::SYNTAX_ERROR;

	// The section name was lower-cased when the command list was parsed,
	// so the keys agree with the ones the section tables hold.
	wstring resource_id(target);
	wstring key;

	BackendResource *resource = FindBySectionName(m_environment, resource_id, m_ini_namespace, &key,
			[this](const wstring &name) { return m_environment.FindCustomResource(name); });
	if (!resource)
		return IniParserResult::SYNTAX_ERROR;

	m_out.custom_resource = resource;
	m_spec.custom_resource_name = key;
	m_spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;

	return IniParserResult::TOKEN_FOUND;
}

// Bounds of a range written as "<start>:<end>" inside brackets, for
// PoolFoo[$a:$b] and ps-t[$a:$b] alike. `colon` is their separator in `text`.
// Both bounds are left unset when either expression does not parse.
bool ResourceTargetParser::ParseRangeBounds(const wstring &text, size_t colon)
{
	wstring start_text = text.substr(0, colon);
	wstring end_text = text.substr(colon + 1);

	std::unique_ptr<Expression> start = ParseCommandExpression(m_environment, start_text, m_ini_namespace, m_scope);
	if (!start)
		return false;

	std::unique_ptr<Expression> end = ParseCommandExpression(m_environment, end_text, m_ini_namespace, m_scope);
	if (!end)
		return false;

	m_out.range_start = std::move(start);
	m_out.range_end = std::move(end);
	return true;
}

IniParserResult ResourceTargetParser::ParsePool(const wchar_t *&target, size_t length, bool is_source)
{
	if (length < 5 || wcsncmp(target, L"pool", 4))
		return IniParserResult::TOKEN_NOT_FOUND;

	wstring pool_id;
	wstring pool_index_text;

	if (target[length - 1] == L']')
	{
		// Parse PoolName[$id] or PoolName[0]
		const wchar_t *pool_index_open_pos = wcschr(target, L'[');
		if (pool_index_open_pos && pool_index_open_pos > target) {
			pool_index_text = wstring(pool_index_open_pos + 1, target + length - 1);
			length = pool_index_open_pos - target;
			pool_id = wstring(target, target + length);
		}
		else {
			// Invalid syntax (opening `[` not found or located after closing `]`)
			return IniParserResult::SYNTAX_ERROR;
		}
	}
	else if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_IDENTITY)
	{
		// Treat @PoolName as POOL_IDENTITY
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_IDENTITY;
		pool_id = wstring(target);
	}
	else if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_INDEX
			|| m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_SIZE)
	{
		// Treat #PoolName and PoolName->Size as POOL_SIZE
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_SIZE;
		pool_id = wstring(target);
	}
	else if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE
			|| m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
	{
		pool_id = wstring(target);
	}

	if (!pool_id.empty()) {
		m_out.pool = FindBySectionName(m_environment, pool_id, m_ini_namespace, nullptr,
				[this](const wstring &name) { return m_environment.FindPool(name); });
		m_spec.custom_resource_name = pool_id;
	}

	if (m_out.pool == nullptr)
		return IniParserResult::SYNTAX_ERROR;

	// No pool index specified, treat target as non-evaluatable pool.
	if (pool_index_text.empty()) {
		m_spec.type = ResourceCopyTargetType::POOL;
		return IniParserResult::TOKEN_FOUND;
	}

	// Pool range operation. Only DST is supported for now.
	if (pool_index_text == L"*") {
		if (is_source)
			return IniParserResult::SYNTAX_ERROR;
		m_spec.type = ResourceCopyTargetType::POOL;
		if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE;
		else
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE;
		return IniParserResult::TOKEN_FOUND;
	}

	// Pool range: PoolFoo[$a:$b], resources only.
	size_t colon = pool_index_text.find(L':');
	if (colon != wstring::npos) {
		if (m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
			return IniParserResult::SYNTAX_ERROR;

		if (!ParseRangeBounds(pool_index_text, colon))
			return IniParserResult::SYNTAX_ERROR;

		m_spec.type = ResourceCopyTargetType::POOL;
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_RANGE;
		return IniParserResult::TOKEN_FOUND;
	}

	if (m_environment.PoolHasStaticIndex(*m_out.pool))
		return ParseStaticPoolIndex(pool_index_text, is_source);

	return ParseDynamicPoolIndex(pool_index_text);
}

// Statically resolves the custom resource or variable from the pool.
IniParserResult ResourceTargetParser::ParseStaticPoolIndex(const wstring &index_text, bool is_source)
{
	float static_pool_index;
	if (!TryParseFloatLiteral(index_text, static_pool_index))
		return IniParserResult::SYNTAX_ERROR;

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
	{
		m_out.pool_variable = m_environment.StaticPoolVariable(*m_out.pool, static_pool_index, !is_source);
		m_spec.type = ResourceCopyTargetType::VARIABLE;
		return IniParserResult::TOKEN_FOUND;
	}

	m_out.custom_resource = m_environment.StaticPoolResource(*m_out.pool, static_pool_index, !is_source);
	m_spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	return IniParserResult::TOKEN_FOUND;
}

// The custom resource or variable is resolved dynamically when the operation runs.
IniParserResult ResourceTargetParser::ParseDynamicPoolIndex(const wstring &index_text)
{
	m_out.pool_dynamic_index = ParseCommandExpression(m_environment, index_text, m_ini_namespace, m_scope);
	if (!m_out.pool_dynamic_index)
		return IniParserResult::SYNTAX_ERROR;

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
		m_spec.type = ResourceCopyTargetType::VARIABLE;
	else
		m_spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;

	return IniParserResult::TOKEN_FOUND;
}

// Slot given in brackets: ps-t[$i] (any slot type) or ps-t[$a:$b] (t, u, cb).
IniParserResult ResourceTargetParser::ParseSlotExpression(const wchar_t *text, size_t length)
{
	struct SlotTypeInfo {
		const wchar_t *keyword; // Follows the stage letter when has_stage
		size_t len;
		ResourceCopyTargetType type;
		bool has_stage;
		bool range_allowed;
		unsigned max_slot_count;
	};

	const BackendLimits &limits = m_environment.Limits();

	const SlotTypeInfo slot_types[] = {
		{ L"o",    1, ResourceCopyTargetType::RENDER_TARGET,         false, false, limits.render_targets          },
		{ L"vb",   2, ResourceCopyTargetType::VERTEX_BUFFER,         false, false, limits.vertex_buffers          },
		{ L"so",   2, ResourceCopyTargetType::STREAM_OUTPUT,         false, false, limits.stream_outputs          },
		{ L"s-t",  3, ResourceCopyTargetType::SHADER_RESOURCE,       true,  true,  limits.shader_resources        },
		{ L"s-u",  3, ResourceCopyTargetType::UNORDERED_ACCESS_VIEW, true,  true,  limits.unordered_access_views },
		{ L"s-cb", 4, ResourceCopyTargetType::CONSTANT_BUFFER,       true,  true,  limits.constant_buffers        },
	};

	const wchar_t *open = wmemchr(text, L'[', length);
	if (!open || text[length - 1] != L']')
		return IniParserResult::TOKEN_NOT_FOUND;

	size_t prefix_len = open - text;
	const SlotTypeInfo *info = nullptr;
	for (const auto &t : slot_types) {
		if (t.has_stage) {
			if (prefix_len == t.len + 1 && is_shader_resource(text[0]) && !wmemcmp(text + 1, t.keyword, t.len)) {
				m_spec.shader_type = text[0];
				info = &t;
				break;
			}
		} else if (prefix_len == t.len && !wmemcmp(text, t.keyword, t.len)) {
			info = &t;
			break;
		}
	}
	if (!info)
		return IniParserResult::TOKEN_NOT_FOUND;

	if (info->type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW && m_spec.shader_type != L'p' && m_spec.shader_type != L'c')
		return IniParserResult::SYNTAX_ERROR;

	m_spec.type = info->type;
	m_spec.max_slot = info->max_slot_count;

	wstring inner(open + 1, text + length - 1);

	ParsedFilterTarget filter;
	if (ParseFilterTarget(inner.c_str(), false, m_ini_namespace, m_scope, m_environment, &filter)) {
		m_out.slot_filter = filter.filter;
		m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::SLOT_FILTER;
		return IniParserResult::TOKEN_FOUND;
	}

	size_t colon = inner.find(L':');

	if (colon == wstring::npos) {
		m_out.slot_expression = ParseCommandExpression(m_environment, inner, m_ini_namespace, m_scope);
		if (!m_out.slot_expression)
			return IniParserResult::SYNTAX_ERROR;
		return IniParserResult::TOKEN_FOUND;
	}

	if (!info->range_allowed || m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
		return IniParserResult::SYNTAX_ERROR;

	if (!ParseRangeBounds(inner, colon))
		return IniParserResult::SYNTAX_ERROR;

	m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::SLOT_RANGE;
	return IniParserResult::TOKEN_FOUND;
}

IniParserResult ResourceTargetParser::ParsePipelineSlot(const wchar_t *&target, size_t length, bool is_source)
{
	if (length > 2 && target[length - 1] == L']') {
		IniParserResult expression_ret = ParseSlotExpression(target, length);
		if (expression_ret != IniParserResult::TOKEN_NOT_FOUND)
			return expression_ret;
	}

	struct TargetInfo {
		const wchar_t *keyword;
		size_t len;
		ResourceCopyTargetType type;
		bool source_only;
		bool has_stage = false;
		unsigned BackendLimits::*max_slot_count = nullptr;
		// Length of the keyword that precedes the slot number, counted after the stage letter when has_stage
		size_t prefix_len = 0;
	};

	// Targets with a slot number match "<keyword><number>", and keyword names the part before the number.
	static constexpr TargetInfo targets[] = {
		{ L"ib",            2, ResourceCopyTargetType::INDEX_BUFFER,          false                                                           },
		// o7 (length: min = 2, max = 2)
		{ L"o",             2, ResourceCopyTargetType::RENDER_TARGET,         false, false, &BackendLimits::render_targets,          1 },
		// XXX: Any reason to allow access to sequential swap chains? Given
		// they either won't exist or are read only I can't think of one.
		{ L"bb",            2, ResourceCopyTargetType::SWAP_CHAIN,            true,                                                           },
		{ L"od",            2, ResourceCopyTargetType::DEPTH_STENCIL_TARGET,  false,                                                          },
		// vb31 (length: min = 3, max = 4)
		{ L"vb",            3, ResourceCopyTargetType::VERTEX_BUFFER,         false, false, &BackendLimits::vertex_buffers,          2 },
		// so3 (length: min = 3, max = 3)
		{ L"so",            3, ResourceCopyTargetType::STREAM_OUTPUT,         false, false, &BackendLimits::stream_outputs,          2 },
		{ L"this",          4, ResourceCopyTargetType::THIS_RESOURCE,         false,                                                          },
		{ L"null",          4, ResourceCopyTargetType::EMPTY,                 true,                                                           },
		{ L"r_bb",          4, ResourceCopyTargetType::REAL_SWAP_CHAIN,       true,                                                           },
		{ L"f_bb",          4, ResourceCopyTargetType::FAKE_SWAP_CHAIN,       true,                                                           },
		// vs-t127 (length: min = 5, max = 7)
		{ L"s-t",           5, ResourceCopyTargetType::SHADER_RESOURCE,       false,  true, &BackendLimits::shader_resources,        3 },
		// cs-u7 (length: min = 5, max = 5)
		{ L"s-u",           5, ResourceCopyTargetType::UNORDERED_ACCESS_VIEW, false,  true, &BackendLimits::unordered_access_views,  3 },
		// vs-cb13 (length: min = 6, max = 7)
		{ L"s-cb",          6, ResourceCopyTargetType::CONSTANT_BUFFER,       false,  true, &BackendLimits::constant_buffers,        4 },
		// Alternate means to assign IniParams
		{ L"iniparams",     9, ResourceCopyTargetType::INI_PARAMS,            true,                                                           },
		{ L"cursor_mask",  11, ResourceCopyTargetType::CURSOR_MASK,           true,                                                           },
		{ L"cursor_color", 12, ResourceCopyTargetType::CURSOR_COLOR,          true,                                                           },
	};

	const BackendLimits &limits = m_environment.Limits();

	// Consume member keyword (adjust `target` and `length` accordingly).
	for (const auto &t : targets) {
		// Targets are listed by ASC length. Exit loop if token length is shorter than minimal length of current target.
		if (length < t.len)
			break;
		// Skip to next target if this one has to be a source (rhd), but destination (lhd) is being parsed (avoids unneeded "wmemcmp" calls).
		if (t.source_only && !is_source)
			continue;
		// Match token against pattern with shader type and slot id.
		if (t.has_stage) {
			// swscanf_s stored the stage letter before it looked at the rest of the pattern,
			// and the resolved-resource key compares it, so it is stored even when the pattern then fails.
			m_spec.shader_type = target[0];
			unsigned slot;
			if (match_prefixed_number(target + 1, length - 1, t.keyword, t.prefix_len, &slot) && slot < limits.*t.max_slot_count) {
				m_spec.slot = slot;
				m_spec.type = t.type;
				if (m_spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW) {
					// These views are only valid for pixel and compute shaders:
					if (m_spec.shader_type != L'p' && m_spec.shader_type != L'c') {
						return IniParserResult::SYNTAX_ERROR;
					}
				}
				return is_shader_resource(m_spec.shader_type) ? IniParserResult::TOKEN_FOUND : IniParserResult::SYNTAX_ERROR;
			}
		}
		// Match token against pattern with slot id only.
		else if (t.max_slot_count)
		{
			unsigned slot;
			if (match_prefixed_number(target, length, t.keyword, t.prefix_len, &slot) && slot < limits.*t.max_slot_count) {
				m_spec.slot = slot;
				m_spec.type = t.type;
				return IniParserResult::TOKEN_FOUND;
			}
		}
		// Match token against exact string.
		else if (token_equals(target, length, t.keyword, t.len)) {
			m_spec.type = t.type;

			if (m_spec.type & ResourceCopyTargetType::SWAP_CHAIN_MASK) {
				// Holding a reference on the back buffer will prevent
				// ResizeBuffers() from working, so forbid caching any views of
				// the back buffer. Leaving it bound could also be a problem,
				// but since this is usually only used from custom shader
				// sections they will take care of unbinding it automatically:
				m_spec.forbid_view_cache = true;
			}

			return IniParserResult::TOKEN_FOUND;
		}
	}

	return IniParserResult::TOKEN_NOT_FOUND;
}

}

bool ParseResourceTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, VariableScope *scope,
		bool allow_custom, bool allow_range, ParseEnvironment &environment, ParsedResourceTarget *out)
{
	ResourceTargetParser parser(*out, ini_namespace, scope, environment);

	return parser.Parse(target, is_source, allow_custom, allow_range);
}

}
