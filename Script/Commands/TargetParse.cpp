#include "Script/Commands/TargetParse.h"
#include <cwchar>
#include "Script/Commands/ArgumentReader.h"
#include <cassert>
#include <climits>
#include <string>
#include <string_view>
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Core/State/CoreState.h"
#include "Core/Text.h"
#include "Common/EnumName.h"
#include "Script/Ini/ResourceDesc.h"

using std::wstring;

namespace xxmi {

namespace {

// Walks back from the closing parenthesis at the end so that nested parentheses, as in Match((a | b) & c), pair up.
const wchar_t *FindMatchingParenthesis(const wchar_t *target, const size_t length)
{
	size_t depth = 0;

	for (size_t i = length; i-- > 0;) {
		if (target[i] == L')')
			++depth;
		else if (target[i] == L'(' && --depth == 0)
			return target + i;
	}

	return nullptr;
}

// A "(" left open before the member call, as in Match((a | b), would pair with the wrong one when read from the end.
bool HasUnclosedParenthesis(const wchar_t *begin, const wchar_t *end)
{
	size_t depth = 0;

	for (const wchar_t *c = begin; c < end; ++c) {
		if (*c == L'(')
			++depth;
		else if (*c == L')' && depth > 0)
			--depth;
	}

	return depth > 0;
}

// Per thread: ini files load on more than one thread.
thread_local size_t resource_target_nesting = 0;

class ResourceTargetNestingGuard {
public:
	ResourceTargetNestingGuard() { ++resource_target_nesting; }
	~ResourceTargetNestingGuard() { --resource_target_nesting; }

	ResourceTargetNestingGuard(const ResourceTargetNestingGuard &) = delete;
	ResourceTargetNestingGuard &operator=(const ResourceTargetNestingGuard &) = delete;

	bool exceeded() const { return resource_target_nesting > kMaxResourceTargetNesting; }
};

}

IniParserResult ExtractMemberArguments(const wchar_t *target, size_t &length, const wchar_t *&args_start, const wchar_t *&args_end)
{
	args_start = nullptr;
	args_end = nullptr;

	if (length == 0 || target[length - 1] != L')')
		return IniParserResult::TOKEN_NOT_FOUND;

	const wchar_t *open = FindMatchingParenthesis(target, length);

	if (!open || open <= target || HasUnclosedParenthesis(target, open))
		return IniParserResult::SYNTAX_ERROR;

	// Remove "(...)" from target.
	args_start = open + 1;
	args_end = target + length - 1;

	length = open - target;

	return IniParserResult::TOKEN_FOUND;
}

bool SuffixEquals(const wchar_t *str, const size_t len, const wchar_t *suffix, const size_t suffix_len)
{
	return len >= suffix_len && !wmemcmp(str + len - suffix_len, suffix, suffix_len);
}

bool ParseMemberArguments(const wchar_t *keyword, const std::array<MemberArgType, kMaxMemberArgs> &types,
		const wchar_t *args_start, const wchar_t *args_end, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, ParsedMemberArgs &out)
{
	size_t num_args = 0;
	while (num_args < types.size() && types[num_args] != MemberArgType::None)
		++num_args;

	if (!args_start)
		return num_args == 0;

	wstring argument_text(args_start, args_end - args_start);

	ArgumentReader args(keyword, argument_text, environment.LineSection(), ini_namespace, scope, environment);
	const wstring ini_line = environment.LineText();

	for (size_t i = 0; i < num_args; i++) {
		ParsedMemberArg &arg = out[i];

		switch (types[i]) {
		case MemberArgType::String: {
			wstring value;

			if (!args.GetToken(&value, ArgumentReader::PeekMode::Argument))
				return args.Fail(ini_line);

			arg.constant_string = value;
			arg.type = MemberArgType::String;
			break;
		}

		case MemberArgType::Hash: {
			uint64_t hash;

			if (!args.GetHash(&hash))
				return args.Fail(ini_line);

			arg.constant_hash = hash;
			arg.type = MemberArgType::Hash;
			break;
		}

		case MemberArgType::Resource: {
			const ResourceTargetNestingGuard nesting;

			if (nesting.exceeded())
				return args.FailWith(L"Resource targets are nested too deeply (at most " + std::to_wstring(kMaxResourceTargetNesting) + L" levels)", ini_line);

			auto resource = std::make_unique<ParsedResourceTarget>();

			if (!args.GetParsedTarget(resource.get(), true, ArgumentReader::PeekMode::Token, false, false))
				return args.Fail(ini_line);

			arg.resource = std::move(resource);
			arg.type = MemberArgType::Resource;
			break;
		}

		case MemberArgType::Filter: {
			ParsedFilterTarget filter;

			if (!args.GetParsedFilter(&filter, true, ArgumentReader::PeekMode::Token, true))
				return args.Fail(ini_line);

			arg.filter = std::make_unique<ParsedFilterTarget>(filter);
			arg.type = MemberArgType::Filter;
			break;
		}

		case MemberArgType::Match: {
			auto match = std::make_unique<ParsedSlotMatch>();

			if (!args.GetSlotMatch(match.get()))
				return args.Fail(ini_line);

			arg.match = std::move(match);
			arg.type = MemberArgType::Match;
			break;
		}

		case MemberArgType::Unsigned:
		case MemberArgType::Signed:
		case MemberArgType::Float: {
			std::unique_ptr<Expression> expression;

			if (!args.GetParsedExpression(&expression))
				return false;

			arg.expression = std::move(expression);
			arg.type = types[i];
			break;
		}

		default:
			return false;
		}

		if (i + 1 < num_args) {
			if (!args.ConsumeSeparator(SeparatorMode::Comma))
				return args.Fail(ini_line);
		}
	}

	return args.Finished();
}

}

using std::wstring;

namespace xxmi {

namespace {

constexpr bool is_shader_resource(const wchar_t shader_type)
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
bool match_prefixed_number(const wchar_t *text, const size_t length, const wchar_t *prefix, const size_t prefix_len, unsigned *number)
{
	if (wcsncmp(text, prefix, prefix_len) != 0)
		return false;

	const wchar_t *digits = text + prefix_len;
	wchar_t *end = nullptr;
	const unsigned long long value = wcstoull(digits, &end, 10);

	if (end == digits || end != text + length || value > UINT_MAX)
		return false;

	*number = static_cast<unsigned>(value);
	return true;
}

constexpr std::wstring_view kGameBindingPrefix = L"src-";

// The slots whose binds by the game are recorded.
bool IsGameBindingType(const ResourceCopyTargetType type)
{
	switch (type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
	case ResourceCopyTargetType::CONSTANT_BUFFER:
	case ResourceCopyTargetType::VERTEX_BUFFER:
	case ResourceCopyTargetType::INDEX_BUFFER:
		return true;

	default:
		return false;
	}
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
	bool ParseSoundSource(const wchar_t *target);

private:
	ParsedResourceTarget &m_out;
	ResourceTargetSpec &m_spec;
	const wstring *m_ini_namespace;
	VariableScope *m_scope;
	ParseEnvironment &m_environment;
	// The target starts with `$`.
	bool m_has_variable_prefix = false;
	// The target names one variable of a pool.
	// A member such as ->Match(x) replaces the evaluation mode that says so.
	bool m_is_pool_variable = false;
	bool m_reads_sound = false;

	bool Accept(IniParserResult ret, bool allow_range);
	IniParserResult ParsePrefix(const wchar_t *&target, size_t &length);
	IniParserResult ParsePoolVariable(const wchar_t *&target, size_t length, wstring &temp_target, bool is_source);
	IniParserResult ParseMember(const wchar_t *&target, size_t &length, wstring &temp_target);
	IniParserResult ParseCustomResource(const wchar_t *&target, size_t length);
	IniParserResult ParsePool(const wchar_t *&target, size_t length, bool is_source);
	IniParserResult SplitPoolTarget(const wchar_t *target, size_t length, wstring &pool_id, wstring &pool_index_text);
	IniParserResult ParsePoolIndex(const wstring &pool_index_text, bool is_source);
	IniParserResult ParseFilterPoolTarget(const wstring &index_text, bool is_source);
	IniParserResult ParsePoolMatch(bool is_source);
	IniParserResult ParseFilterPoolKey(const wstring &index_text, bool is_source);
	IniParserResult RejectFilterOnPool(const wstring &index_text);
	wstring FilterPoolText() const;
	bool NamesDeclaredVariable() const;
	BackendObject *FindFilterKey(const wstring &text);
	IniParserResult WarnSyntax(std::initializer_list<std::wstring_view> parts);
	IniParserResult ParseStaticPoolIndex(const wstring &index_text, bool is_source);
	IniParserResult ParseDynamicPoolIndex(const wstring &index_text);
	bool ParseRangeBounds(const wstring &text, size_t colon);
	IniParserResult ParseSlotExpression(std::wstring_view text, bool is_source);
	IniParserResult ParseSlotBrackets(const wstring &inner, bool range_allowed, bool is_source);
	IniParserResult ParsePipelineSlot(const wchar_t *&target, size_t length, bool is_source);
	bool NamesGameBinding(const wchar_t *target) const;
	IniParserResult ParseGameBinding(const wchar_t *target, size_t length, bool is_source);
	void WarnIfNullMatch(IniParserResult ret);
};

bool ResourceTargetParser::Parse(const wchar_t *target, const bool is_source, const bool allow_custom, const bool allow_range)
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
			// Parse pool variable (e.g. `$PoolFoo[0]` or `$PoolFoo->Match(ps-t0)`).
			ret = ParsePoolVariable(target, length, temp_target, is_source);
			return Accept(ret, allow_range);
		}

		// Consume an optional resource member suffix (e.g. `->HashRegion(0, 16)` or `->Length`).
		ret = ParseMember(target, length, temp_target);
		if (ret == IniParserResult::SYNTAX_ERROR)
			return false;
	}

	// Parse the remainder as a slot the game bound (e.g. `src-ps-t0`).
	if (NamesGameBinding(target))
		return Accept(ParseGameBinding(target, length, is_source), allow_range);

	if (allow_custom)
	{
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
	if (ret != IniParserResult::TOKEN_NOT_FOUND) {
		WarnIfNullMatch(ret);
		return Accept(ret, allow_range);
	}

	return false;
}

bool ResourceTargetParser::ParseSoundSource(const wchar_t *target)
{
	m_reads_sound = true;

	return Parse(target, true, true, true);
}

void ResourceTargetParser::WarnIfNullMatch(const IniParserResult ret)
{
	if (ret != IniParserResult::TOKEN_FOUND || m_spec.type != ResourceCopyTargetType::EMPTY
			|| m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE_MATCH)
		return;

	m_environment.Warn(L"null->Match() is always 0: null never holds a resource" + m_environment.LineSuffix(m_ini_namespace), false);
}

// Every ->HashRegion() and ->SpatialHash() operand is parsed through here,
// so noting them covers every command list and expression without walking them.
bool ResourceTargetParser::Accept(const IniParserResult ret, const bool allow_range)
{
	const bool is_range = m_spec.IsRange() || m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE;

	if (ret != IniParserResult::TOKEN_FOUND || (!allow_range && is_range))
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
		m_has_variable_prefix = true;

		if (NamesPoolVariable({ target, length })) {
			m_is_pool_variable = true;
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

// PoolFoo[0]->Match(...) is a match on the element, which the member table below handles.
bool IsBarePoolMatch(const wchar_t *target, size_t length)
{
	if (length < 7 || wcsncmp(target, L"pool", 4))
		return false;

	const wchar_t *arrow = wcsstr(target, L"->");
	return arrow && arrow[-1] != L']';
}

IniParserResult ResourceTargetParser::ParseMember(const wchar_t *&target, size_t &length, wstring &temp_target)
{
	using Member = MemberInfo<ResourceCopyTargetEvaluationMode>;

	if (IsBarePoolMatch(target, length)) {
		static constexpr Member pool_members[] = {
			{ L"->match", 7, ResourceCopyTargetEvaluationMode::RESOURCE_MATCH, {{
				MemberArgType::Resource // The resource or slot to pick for
			}} },
		};

		const IniParserResult ret = xxmi::ParseTargetMember(pool_members, target, length, temp_target, m_spec.evaluation_mode,
				m_out.member_args, m_ini_namespace, m_scope, m_environment);
		if (ret != IniParserResult::TOKEN_NOT_FOUND)
			return ret;
	}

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
		{ L"->match",          7, ResourceCopyTargetEvaluationMode::RESOURCE_MATCH, {{
			MemberArgType::Match // Filters and texture hashes
		}} },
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

IniParserResult ResourceTargetParser::ParseCustomResource(const wchar_t *&target, const size_t length)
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

// Bounds of a range written as "<start>:<end>" inside brackets,
// for PoolFoo[$a:$b] and ps-t[$a:$b] alike. `colon` is their separator in `text`.
// Both bounds are left unset when either expression does not parse.
bool ResourceTargetParser::ParseRangeBounds(const wstring &text, const size_t colon)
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

// Splits "Pool[index]" into the pool name and the text in the brackets;
// a bare name also fixes the evaluation mode that the prefix implies.
IniParserResult ResourceTargetParser::SplitPoolTarget(const wchar_t *target, size_t length, wstring &pool_id, wstring &pool_index_text)
{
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
			|| m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE
			|| m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH)
	{
		pool_id = wstring(target);
	}

	return IniParserResult::TOKEN_FOUND;
}

IniParserResult ResourceTargetParser::ParsePoolVariable(const wchar_t *&target, size_t length, wstring &temp_target, const bool is_source)
{
	if (target[length - 1] != L']' && ParseMember(target, length, temp_target) == IniParserResult::SYNTAX_ERROR)
		return IniParserResult::SYNTAX_ERROR;

	return ParsePool(target, length, is_source);
}

IniParserResult ResourceTargetParser::ParsePool(const wchar_t *&target, size_t length, bool is_source)
{
	if (length < 5 || wcsncmp(target, L"pool", 4))
		return IniParserResult::TOKEN_NOT_FOUND;

	wstring pool_id;
	wstring pool_index_text;

	const IniParserResult split = SplitPoolTarget(target, length, pool_id, pool_index_text);
	if (split != IniParserResult::TOKEN_FOUND)
		return split;

	if (!pool_id.empty()) {
		m_out.pool = FindBySectionName(m_environment, pool_id, m_ini_namespace, nullptr,
				[this](const wstring &name) { return m_environment.FindPool(name); });
		m_spec.custom_resource_name = pool_id;
	}

	if (m_out.pool == nullptr)
		return IniParserResult::SYNTAX_ERROR;

	return ParsePoolIndex(pool_index_text, is_source);
}

// The part of a pool target after the bracket text: filter, whole pool, range or one element.
IniParserResult ResourceTargetParser::ParsePoolIndex(const wstring &pool_index_text, const bool is_source)
{
	if (m_environment.PoolIsFilterIndexed(*m_out.pool))
		return ParseFilterPoolTarget(pool_index_text, is_source);

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH && pool_index_text.empty())
		return RejectFilterOnPool(pool_index_text);

	if (FindFilterKey(pool_index_text))
		return RejectFilterOnPool(pool_index_text);

	// No pool index specified, treat target as non-evaluatable pool.
	if (pool_index_text.empty()) {
		m_spec.type = ResourceCopyTargetType::POOL;
		return IniParserResult::TOKEN_FOUND;
	}

	// Pool range operation. Only DST and the sounds of a pool are supported for now.
	if (pool_index_text == L"*") {
		if (is_source && !(m_reads_sound && m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE))
			return IniParserResult::SYNTAX_ERROR;
		m_spec.type = ResourceCopyTargetType::POOL;
		if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE)
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE;
		else
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE;
		return IniParserResult::TOKEN_FOUND;
	}

	// Pool range: PoolFoo[$a:$b] for resources, $PoolFoo[$a:$b] for variables.
	const size_t colon = pool_index_text.find(L':');
	if (colon != wstring::npos) {
		const bool is_variable = m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE;
		if (!is_variable && m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
			return IniParserResult::SYNTAX_ERROR;

		if (!ParseRangeBounds(pool_index_text, colon))
			return IniParserResult::SYNTAX_ERROR;

		m_spec.type = ResourceCopyTargetType::POOL;
		m_spec.evaluation_mode = is_variable
			? ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE
			: ResourceCopyTargetEvaluationMode::POOL_RANGE;
		return IniParserResult::TOKEN_FOUND;
	}

	if (m_environment.PoolHasStaticIndex(*m_out.pool))
		return ParseStaticPoolIndex(pool_index_text, is_source);

	return ParseDynamicPoolIndex(pool_index_text);
}

BackendObject *ResourceTargetParser::FindFilterKey(const wstring &text)
{
	if (text.empty())
		return nullptr;

	return FindBySectionName(m_environment, text, m_ini_namespace, nullptr,
			[this](const wstring &name) { return m_environment.FindFilter(name); });
}

IniParserResult ResourceTargetParser::WarnSyntax(const std::initializer_list<std::wstring_view> parts)
{
	WarnLine(m_environment, m_ini_namespace, parts);
	m_out.rejected = true;

	return IniParserResult::SYNTAX_ERROR;
}

// A filter as the key of a pool that is not keyed by filters, or a match on one.
IniParserResult ResourceTargetParser::RejectFilterOnPool(const wstring &index_text)
{
	const wstring &name = m_environment.PoolName(*m_out.pool);
	const bool is_match = index_text.empty();

	return WarnSyntax({ L"Pool ", name, L" is not keyed by filters: add pool_index_type = filter to [", name, L"] to use ", name,
			is_match ? L"->Match(x)" : L"[", index_text, is_match ? L"" : L"]" });
}

// The pool as the rejected line wrote it: `$PoolFoo` for a variable, `PoolFoo` for a resource.
wstring ResourceTargetParser::FilterPoolText() const
{
	return (m_is_pool_variable ? L"$" : L"") + m_environment.PoolName(*m_out.pool);
}

// `$PoolFoo` reads a variable declared with that name, even when a pool has the name too.
bool ResourceTargetParser::NamesDeclaredVariable() const
{
	const wstring name = L"$" + m_spec.custom_resource_name;
	ScriptVariable *variable = nullptr;

	return find_local_variable(name, m_scope, &variable) || find_global_variable(name, m_ini_namespace, &variable);
}

IniParserResult ResourceTargetParser::ParseFilterPoolTarget(const wstring &index_text, bool is_source)
{
	const wstring &name = m_environment.PoolName(*m_out.pool);

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH && !index_text.empty())
		return WarnSyntax({ L"Filter pool ", name, L" has no entry to match at ", index_text, L": pick one for a resource with ",
				name, L"->Match(x)" });

	if (m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH)
		return ParsePoolMatch(is_source);

	if (is_source && m_has_variable_prefix && m_spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_IDENTITY) {
		if (NamesDeclaredVariable())
			return IniParserResult::SYNTAX_ERROR;

		return WarnSyntax({ FilterPoolAdvice(name, FilterPoolUse::READ) });
	}

	if (index_text.empty() && !m_is_pool_variable) {
		m_spec.type = ResourceCopyTargetType::POOL;
		return IniParserResult::TOKEN_FOUND;
	}

	if (index_text.empty() || index_text == L"*" || index_text.find(L':') != wstring::npos)
		return WarnSyntax({ L"Filter pool ", name, L" has no index range: its keys are filters, as in ", FilterPoolText(),
				L"[Filter.Name]" });

	return ParseFilterPoolKey(index_text, is_source);
}

// PoolFoo->Match(x) reads like the resource it picks, so the target becomes a custom resource that is resolved when it runs;
// $PoolFoo->Match(x) becomes a pool variable the same way.
// The operand to pick for stays in member_args[0].
IniParserResult ResourceTargetParser::ParsePoolMatch(bool is_source)
{
	const wstring pool = FilterPoolText();

	if (!is_source)
		return WarnSyntax({ L"Cannot assign to ", pool, L"->Match(x): store with ", pool,
				m_is_pool_variable ? L"[Filter.Name] = value" : L"[Filter.Name] = ref Resource.Name" });

	m_spec.type = m_is_pool_variable ? ResourceCopyTargetType::VARIABLE : ResourceCopyTargetType::CUSTOM_RESOURCE;
	m_spec.evaluation_mode = m_is_pool_variable ? ResourceCopyTargetEvaluationMode::VARIABLE
			: ResourceCopyTargetEvaluationMode::RESOURCE;
	m_spec.pool_match = true;

	return IniParserResult::TOKEN_FOUND;
}

// The key must be a filter that tells resources apart by hash or dhash.
// A resource under it is only the target of a store; a variable or a sound can be read as well.
IniParserResult ResourceTargetParser::ParseFilterPoolKey(const wstring &index_text, bool is_source)
{
	const wstring &name = m_environment.PoolName(*m_out.pool);
	BackendObject *filter = FindFilterKey(index_text);

	if (!filter)
		return WarnSyntax({ L"Filter pool ", name, L" is keyed by filters, but ", index_text, L" is not one: write ",
				FilterPoolText(), L"[Filter.Name]" });

	if (!m_is_pool_variable && ((is_source && !m_reads_sound) || m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE))
		return WarnSyntax({ L"A resource under a filter key of pool ", name, L" can only be assigned to: read it with ", name,
				L"->Match(x), or a variable with $", name, L"[Filter.Name]" });

	if (!m_environment.FilterHasMatchKey(*filter))
		return WarnSyntax({ L"Filter ", m_environment.FilterName(*filter), L" cannot be a key of pool ", name,
				L": it needs match_hash or match_dhash" });

	m_out.pool_filter = filter;

	if (m_is_pool_variable) {
		m_spec.type = ResourceCopyTargetType::VARIABLE;
		return IniParserResult::TOKEN_FOUND;
	}

	m_spec.type = ResourceCopyTargetType::POOL;
	m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::POOL_FILTER_ENTRY;

	return IniParserResult::TOKEN_FOUND;
}

// Statically resolves the custom resource or variable from the pool.
IniParserResult ResourceTargetParser::ParseStaticPoolIndex(const wstring &index_text, const bool is_source)
{
	float static_pool_index;
	if (!TryParseFloatLiteral(index_text, static_pool_index))
		return IniParserResult::SYNTAX_ERROR;

	m_out.static_pool_index = static_pool_index;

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
IniParserResult ResourceTargetParser::ParseSlotExpression(const std::wstring_view text, const bool is_source)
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

	const size_t open = text.find(L'[');

	if (open == std::wstring_view::npos || text.back() != L']')
		return IniParserResult::TOKEN_NOT_FOUND;

	const size_t prefix_len = open;
	const SlotTypeInfo *info = nullptr;

	for (const auto &t : slot_types) {
		if (t.has_stage) {
			if (prefix_len == t.len + 1 && is_shader_resource(text[0]) && text.substr(1, t.len) == t.keyword) {
				m_spec.shader_type = text[0];
				info = &t;
				break;
			}
		} else if (prefix_len == t.len && text.substr(0, t.len) == t.keyword) {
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

	wstring inner(text.substr(open + 1, text.size() - open - 2));

	return ParseSlotBrackets(inner, info->range_allowed, is_source);
}

// The text between the brackets of a slot: a filter, one expression or a range of two.
IniParserResult ResourceTargetParser::ParseSlotBrackets(const wstring &inner, const bool range_allowed, const bool is_source)
{
	ParsedFilterTarget filter;

	if (ParseFilterTarget(inner.c_str(), false, m_ini_namespace, m_scope, m_environment, &filter)) {
		if (is_source && !m_spec.game_binding)
			return WarnSyntax({ L"[", inner, L"] only picks a slot to assign to: read the matching slot with src-, as in src-ps-t[",
					inner, L"]" });

		m_out.slot_filter = filter.filter;

		// src-ps-t[FilterA] is one slot, picked when the line runs, so it keeps its members.
		if (!m_spec.game_binding)
			m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::SLOT_FILTER;

		return IniParserResult::TOKEN_FOUND;
	}

	const size_t colon = inner.find(L':');

	if (colon == wstring::npos) {
		m_out.slot_expression = ParseCommandExpression(m_environment, inner, m_ini_namespace, m_scope);

		if (!m_out.slot_expression)
			return IniParserResult::SYNTAX_ERROR;

		return IniParserResult::TOKEN_FOUND;
	}

	if (!range_allowed || m_spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
		return IniParserResult::SYNTAX_ERROR;

	if (!ParseRangeBounds(inner, colon))
		return IniParserResult::SYNTAX_ERROR;

	m_spec.evaluation_mode = ResourceCopyTargetEvaluationMode::SLOT_RANGE;

	return IniParserResult::TOKEN_FOUND;
}

IniParserResult ResourceTargetParser::ParsePipelineSlot(const wchar_t *&target, const size_t length, const bool is_source)
{
	if (length > 2 && target[length - 1] == L']') {
		const IniParserResult expression_ret = ParseSlotExpression(std::wstring_view(target, length), is_source);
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
				// Holding a reference on the back buffer will prevent ResizeBuffers() from working,
				// so forbid caching any views of the back buffer.
				// Leaving it bound could also be a problem,
				// but since this is usually only used from custom shader sections they will take care of unbinding it automatically:
				m_spec.forbid_view_cache = true;
			}

			return IniParserResult::TOKEN_FOUND;
		}
	}

	return IniParserResult::TOKEN_NOT_FOUND;
}

// `$src-1` subtracts from a variable.
bool ResourceTargetParser::NamesGameBinding(const wchar_t *target) const
{
	return !m_has_variable_prefix && std::wstring_view(target).starts_with(kGameBindingPrefix);
}

IniParserResult ResourceTargetParser::ParseGameBinding(const wchar_t *target, const size_t length, const bool is_source)
{
	const std::wstring_view name(target, length);
	const wchar_t *slot_name = target + kGameBindingPrefix.size();

	if (!is_source)
		return WarnSyntax({ name, L" is read-only: assign to ", slot_name });

	m_spec.game_binding = true;

	const IniParserResult ret = ParsePipelineSlot(slot_name, length - kGameBindingPrefix.size(), is_source);
	if (ret != IniParserResult::TOKEN_FOUND || !IsGameBindingType(m_spec.type)) {
		// The next word of the line is parsed into this same target.
		m_spec.game_binding = false;

		return WarnSyntax({ name, L" is not a game binding: src- needs a t, cb, vb or ib slot, as in src-ps-t0" });
	}

	core_state().config.game_bindings_used = true;

	return IniParserResult::TOKEN_FOUND;
}

}

bool NamesPoolElement(const ParsedResourceTarget &target)
{
	if (!target.pool)
		return false;

	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_FILTER_ENTRY
			|| (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE
				&& target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
}

bool NamesPoolRange(const ParsedResourceTarget &target)
{
	return target.pool
			&& (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE
				|| target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE);
}

bool NamesPoolVariable(const std::wstring_view target)
{
	if (!target.starts_with(L"$pool"))
		return false;

	if (target.ends_with(L']'))
		return true;

	// A `[` before the arrow makes it a match on one element instead.
	const size_t arrow = target.find(L"->");

	return arrow != target.npos && target.substr(arrow).starts_with(L"->match(") && target.find(L'[') > arrow;
}

std::wstring FilterPoolAdvice(const std::wstring &pool_name, const FilterPoolUse use)
{
	switch (use) {
	case FilterPoolUse::READ:
		return JoinText({ L"Filter pool ", pool_name, L" has no value of its own: read $", pool_name, L"[Filter.Name] or $",
				pool_name, L"->Match(x), or ", pool_name, L"->Match(x) for a resource" });

	case FilterPoolUse::ASSIGN_TO_RESOURCE:
		return JoinText({ L"A slot or resource cannot take filter pool ", pool_name, L" or its variables: assign ",
				pool_name, L"->Match(x)" });

	case FilterPoolUse::WRITE:
		return JoinText({ L"Cannot assign to filter pool ", pool_name, L" as a whole: store with $", pool_name,
				L"[Filter.Name] = value or ", pool_name, L"[Filter.Name] = ref Resource.Name" });
	}

	assert(false); // Should never happen.

	return {};
}

bool ParseResourceTarget(const wchar_t *target, const bool is_source, const wstring *ini_namespace, VariableScope *scope,
		const bool allow_custom, const bool allow_range, ParseEnvironment &environment, ParsedResourceTarget *out)
{
	ResourceTargetParser parser(*out, ini_namespace, scope, environment);

	return parser.Parse(target, is_source, allow_custom, allow_range);
}

bool ParsePoolSoundSource(const wstring &target, const wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedResourceTarget *out)
{
	if (!target.starts_with(L"pool"))
		return false;

	ResourceTargetParser parser(*out, ini_namespace, scope, environment);

	return parser.ParseSoundSource(target.c_str()) && (NamesPoolElement(*out) || NamesPoolRange(*out));
}

}

using std::wstring;

namespace xxmi {

namespace {

// "filter" and at least one more character.
constexpr size_t kMinFilterTargetLength = 7;
// The shortest filter name with a member suffix: "filtera->format".
constexpr size_t kMinMemberTargetLength = 15;

void ConsumeIdentityPrefix(const wchar_t *&target, size_t &length, ParsedFilterTarget &out)
{
	if (target[0] != L'@')
		return;

	out.evaluation_mode = ResourceFilterTargetEvaluationMode::FILTER_IDENTITY;
	target++;
	length--;
}

IniParserResult ParseFilterMember(const wchar_t *&target, size_t &length, wstring &temp_target, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, ParsedFilterTarget &out)
{
	if (length < kMinMemberTargetLength)
		return IniParserResult::TOKEN_NOT_FOUND;

	static constexpr MemberInfo<ResourceFilterTargetEvaluationMode> members[] = {
		{ L"->format",      8, ResourceFilterTargetEvaluationMode::FORMAT },
		{ L"->confidence", 12, ResourceFilterTargetEvaluationMode::CONFIDENCE },
	};

	// Filter members take no arguments, so there is nothing to keep of them.
	ParsedMemberArgs unused;

	return ParseTargetMember(members, target, length, temp_target, out.evaluation_mode, unused, ini_namespace, scope,
			environment);
}

}

bool ParseFilterTarget(const wchar_t *target, const bool is_source, const wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedFilterTarget *out)
{
	out->filter = nullptr;

	if (!target)
		return false;

	size_t length = wcslen(target);

	if (length == 4 && is_source && StartsWithNoCase(target, L"null")) {
		out->type = ResourceFilterTargetType::EMPTY;
		return true;
	}

	ConsumeIdentityPrefix(target, length, *out);

	if (length < kMinFilterTargetLength || !StartsWithNoCase(std::wstring_view(target, length), L"filter"))
		return false;

	// The identity prefix excludes a member suffix.
	wstring temp_target;
	if (out->evaluation_mode != ResourceFilterTargetEvaluationMode::FILTER_IDENTITY
			&& ParseFilterMember(target, length, temp_target, ini_namespace, scope, environment, *out)
				== IniParserResult::SYNTAX_ERROR)
		return false;

	BackendObject *filter = FindBySectionName(environment, wstring(target), ini_namespace, nullptr,
			[&](const wstring &key) { return environment.FindFilter(key); });
	if (!filter)
		return false;

	out->filter = filter;
	out->type = ResourceFilterTargetType::FILTER;

	return true;
}

}

namespace xxmi {

namespace {

CustomResourceBindFlags BindFlagsOfSlot(const ResourceCopyTargetType type)
{
	switch (type) {
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return CustomResourceBindFlags::CONSTANT_BUFFER;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return CustomResourceBindFlags::SHADER_RESOURCE;
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return CustomResourceBindFlags::VERTEX_BUFFER;
		case ResourceCopyTargetType::INDEX_BUFFER:
			return CustomResourceBindFlags::INDEX_BUFFER;
		case ResourceCopyTargetType::STREAM_OUTPUT:
			return CustomResourceBindFlags::STREAM_OUTPUT;
		case ResourceCopyTargetType::RENDER_TARGET:
			return CustomResourceBindFlags::RENDER_TARGET;
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
			return CustomResourceBindFlags::DEPTH_STENCIL;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return CustomResourceBindFlags::UNORDERED_ACCESS;
		default:
			return CustomResourceBindFlags::INVALID;
	}
}

}

BackendResource *CustomResourceOf(const ParsedResourceTarget &target, ParseEnvironment &environment)
{
	if (target.custom_resource)
		return target.custom_resource;

	if (!target.pool_dynamic_index && !target.spec.pool_match && target.spec.type != ResourceCopyTargetType::POOL)
		return nullptr;

	if (!target.pool)
		return nullptr;

	return environment.PoolTemplateResource(*target.pool);
}

bool UsageNeededBy(const ParsedResourceTarget &dst, ParseEnvironment &environment, ResourceUsageFlags *out)
{
	switch (dst.spec.type) {
		case ResourceCopyTargetType::CUSTOM_RESOURCE:
		case ResourceCopyTargetType::POOL: {
			// Only the template is consulted: resolving an element would postpone its expiration and could create it.
			const BackendResource *resource = CustomResourceOf(dst, environment);
			if (!resource)
				return false;

			*out = resource->UsageFlags();
			return true;
		}

		// Not known until run time, or nothing to support:
		case ResourceCopyTargetType::THIS_RESOURCE:
		case ResourceCopyTargetType::INI_PARAMS:
		case ResourceCopyTargetType::SWAP_CHAIN:
		case ResourceCopyTargetType::CPU:
			*out = ResourceUsageFlags();
			return true;

		case ResourceCopyTargetType::CONSTANT_BUFFER:
		case ResourceCopyTargetType::SHADER_RESOURCE:
		case ResourceCopyTargetType::VERTEX_BUFFER:
		case ResourceCopyTargetType::INDEX_BUFFER:
		case ResourceCopyTargetType::STREAM_OUTPUT:
		case ResourceCopyTargetType::RENDER_TARGET:
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			*out = ResourceUsageFlags();
			out->bind = BindFlagsOfSlot(dst.spec.type);
			return true;

		default:
			return false;
	}
}

}

namespace xxmi {

namespace {

struct ScissorSideName {
	const wchar_t *name;
	ScissorSide side;
};

constexpr ScissorSideName scissor_side_names[] = {
	{L"left", ScissorSide::Left},
	{L"top", ScissorSide::Top},
	{L"right", ScissorSide::Right},
	{L"bottom", ScissorSide::Bottom},
};

constexpr std::wstring_view dxgi_format_prefix = L"dxgi_format_";
constexpr std::wstring_view d3d11_bind_prefix = L"d3d11_bind_";

// The shortest suffix each prefix is followed by in a valid keyword.
constexpr size_t dxgi_format_min_suffix = 2;
constexpr size_t d3d11_bind_min_suffix = 7;

bool has_keyword_prefix(const std::wstring &token, const std::wstring_view prefix, const size_t min_suffix)
{
	return token.size() >= prefix.size() + min_suffix && !token.compare(0, prefix.size(), prefix);
}

bool parse_scissor_side(const wchar_t *side, ScissorSide *out)
{
	for (const ScissorSideName &entry : scissor_side_names) {
		if (!wcscmp(side, entry.name)) {
			*out = entry.side;
			return true;
		}
	}

	return false;
}

}

bool ParseScissorToken(const std::wstring &token, const unsigned count, ScissorToken *out)
{
	unsigned index = 0;
	int side_start = 0;
	const int ret = ScanNumbers(token.c_str(), L"scissor%u_%n", &index, &side_start);

	if (ret != 1 || index >= count)
		return false;

	if (!parse_scissor_side(token.c_str() + side_start, &out->side))
		return false;

	out->index = index;

	return true;
}

bool ParseConstantKeyword(const std::wstring &token, float *out)
{
	if (has_keyword_prefix(token, dxgi_format_prefix, dxgi_format_min_suffix)) {
		const DxgiFormatCode format = ParseDxgiFormatCode(token.c_str(), false);
		if (format == kDxgiFormatInvalid)
			return false;

		*out = static_cast<float>(format);
		return true;
	}

	if (has_keyword_prefix(token, d3d11_bind_prefix, d3d11_bind_min_suffix)) {
		const CustomResourceBindFlags flags = core::lookup_enum_val<const wchar_t *, CustomResourceBindFlags>(
			CustomResourceBindFlagNames, token.c_str() + d3d11_bind_prefix.size(), CustomResourceBindFlags::INVALID);

		if (flags == CustomResourceBindFlags::INVALID)
			return false;

		*out = static_cast<float>(flags);
		return true;
	}

	return false;
}

}
