#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "Core/SlotMatch.h"
#include "Script/Commands/TargetSpecs.h"
#include "Script/Commands/ParseEnvironment.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include "Core/Expressions/Expressions.h"
#include "Core/Sound/Sound.h"
#include "Core/Variables/Variables.h"
#include "Common/EnumName.h"

namespace xxmi {

// A parsed `->Match(...)` argument. FILTER nodes of the tree index filters, which holds each named filter once.
struct ParsedSlotMatch {
	core::SlotMatchTree tree;
	std::vector<BackendObject *> filters;
};

// Filter names are looked up when this runs, so a filter may be declared after the command that names it.
bool ParseSlotMatchArgument(std::wstring_view text, const std::wstring *ini_namespace, ParseEnvironment &environment,
		ParsedSlotMatch &out, core::SlotMatchError &error);

}

namespace xxmi {

// Both times are in milliseconds, as the offset `play` takes is.
enum class SoundProperty {
	INVALID,
	POSITION,
	LENGTH,
	PLAYING,
	STATUS, // A core::SoundStatus
	SPEED,
	VOLUME,
};

// The [Sound*] section of that name, preferring one of the ini's own namespace, or null.
BackendObject *FindSoundByName(ParseEnvironment &environment, const std::wstring &name, const std::wstring *ini_namespace);

// What the property can be set to, or empty for one that can only be read.
std::optional<core::SoundRange> SettableSoundRange(SoundProperty property);

}

namespace xxmi {

// How many member arguments deep a resource target can nest, as in PoolF->Match(PoolF->Match(ps-t0)).
// Each level parses a whole target again, so the hostile ini text would otherwise set the recursion depth.
constexpr size_t kMaxResourceTargetNesting = 4;

enum class IniParserResult : uint8_t {
	TOKEN_NOT_FOUND = 0,
	TOKEN_FOUND = 1,
	SYNTAX_ERROR = 2,
};

enum class MemberArgType {
	None = 0,
	Float,
	Signed,
	Unsigned,
	String,
	Hash,
	Resource,
	Filter,
	Match,
};

inline constexpr size_t kMaxMemberArgs = 4;

struct ParsedResourceTarget;

// One argument of a member such as ->HashRegion(a, b); which field is set follows type.
struct ParsedMemberArg {
	MemberArgType type = MemberArgType::None;
	std::unique_ptr<Expression> expression;
	std::wstring constant_string;
	uint64_t constant_hash = 0;
	std::unique_ptr<ParsedResourceTarget> resource;
	std::unique_ptr<ParsedFilterTarget> filter;
	std::unique_ptr<ParsedSlotMatch> match;
};

using ParsedMemberArgs = std::array<ParsedMemberArg, kMaxMemberArgs>;

template <typename Mode>
struct MemberInfo {
	const wchar_t *keyword;
	size_t len;
	Mode mode;
	std::array<MemberArgType, kMaxMemberArgs> args{};

	size_t num_args() const
	{
		size_t n = 0;
		while (n < args.size() && args[n] != MemberArgType::None)
			++n;
		return n;
	}
};

// Splits a trailing "(...)" off the target;
// returns SYNTAX_ERROR when the parenthesis cannot belong to a member call.
IniParserResult ExtractMemberArguments(const wchar_t *target, size_t &length, const wchar_t *&args_start, const wchar_t *&args_end);

bool SuffixEquals(const wchar_t *str, size_t len, const wchar_t *suffix, size_t suffix_len);

bool ParseMemberArguments(const wchar_t *keyword, const std::array<MemberArgType, kMaxMemberArgs> &types,
		const wchar_t *args_start, const wchar_t *args_end, const std::wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, ParsedMemberArgs &out);

// Consumes a "->member" suffix of the target if it names one of the count members, filling out with its arguments.
// Takes a range instead of an array reference, so a table of another size shares the instance of its Mode.
template <typename Mode>
IniParserResult ParseTargetMemberRange(const MemberInfo<Mode> *members, const size_t count, const wchar_t *&target,
		size_t &length, std::wstring &temp_target, Mode &evaluation_mode, ParsedMemberArgs &out,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment)
{
	const wchar_t *args_start = nullptr;
	const wchar_t *args_end = nullptr;

	const IniParserResult args_result = ExtractMemberArguments(target, length, args_start, args_end);

	if (args_result == IniParserResult::SYNTAX_ERROR) {
		environment.Warn(L"Unbalanced parentheses in target `" + std::wstring(target, length)
				+ L"`: each ( needs a matching ) after a member name" + environment.LineSuffix(ini_namespace), false);
		return IniParserResult::SYNTAX_ERROR;
	}

	for (const MemberInfo<Mode> &member : std::span(members, count)) {
		if (length < member.len + 2)
			break;

		const wchar_t *member_pos = target + length - member.len;

		if (member_pos[1] != L'>')
			continue;

		if (!SuffixEquals(target, length, member.keyword, member.len))
			continue;

		if (!ParseMemberArguments(member.keyword, member.args, args_start, args_end, ini_namespace, scope, environment, out))
			return IniParserResult::SYNTAX_ERROR;

		evaluation_mode = member.mode;

		length -= member.len;

		temp_target.assign(target, length);
		target = temp_target.c_str();

		return IniParserResult::TOKEN_FOUND;
	}

	return IniParserResult::TOKEN_NOT_FOUND;
}

template <typename Mode, size_t N>
IniParserResult ParseTargetMember(const MemberInfo<Mode> (&members)[N], const wchar_t *&target, size_t &length,
		std::wstring &temp_target, Mode &evaluation_mode, ParsedMemberArgs &out, const std::wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment)
{
	return ParseTargetMemberRange(members, N, target, length, temp_target, evaluation_mode, out, ini_namespace, scope,
			environment);
}

}

namespace xxmi {

// Everything the ini says about a command-list target, with the backend objects it names already looked up.
struct ParsedResourceTarget {
	ResourceTargetSpec spec;
	ParsedMemberArgs member_args;

	// A custom resource named directly, or indexed statically (PoolFoo[0]):
	BackendResource *custom_resource = nullptr;
	BackendObject *pool = nullptr;
	ScriptVariable *pool_variable = nullptr;
	// The index custom_resource or pool_variable was found with, for a static pool:
	std::optional<float> static_pool_index;
	std::unique_ptr<Expression> pool_dynamic_index;

	std::unique_ptr<Expression> slot_expression;
	// Bounds of a slot or pool range:
	std::unique_ptr<Expression> range_start;
	std::unique_ptr<Expression> range_end;
	BackendObject *slot_filter = nullptr;
	// The filter that keys PoolFoo[Filter.A] on a filter pool:
	BackendObject *pool_filter = nullptr;
	// The parser has warned about this target, so the line needs no other warning and gives no command:
	bool rejected = false;
};

// PoolFoo[$i], PoolFoo[Filter.A] or PoolFoo->Match(x): one element, for what it holds rather than for a property of it.
bool NamesPoolElement(const ParsedResourceTarget &target);

// PoolFoo[$a:$b] or PoolFoo[*].
bool NamesPoolRange(const ParsedResourceTarget &target);

// $PoolFoo[...] or $PoolFoo->Match(x): the ways to name one variable of a pool.
bool NamesPoolVariable(std::wstring_view target);

// What a line tried to do with a filter pool, or with its variables, that needs another form.
enum class FilterPoolUse { READ, ASSIGN_TO_RESOURCE, WRITE };

// The warning for that line, with the form to write instead.
std::wstring FilterPoolAdvice(const std::wstring &pool_name, FilterPoolUse use);

// allow_range accepts ps-t[$a:$b], PoolFoo[$a:$b] and the bare forms, for commands that iterate the range.
bool ParseResourceTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		bool allow_custom, bool allow_range, ParseEnvironment &environment, ParsedResourceTarget *out);

// The element or range of a pool to take sounds from. A filter key names an element here, unlike for a resource.
bool ParsePoolSoundSource(const std::wstring &target, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedResourceTarget *out);

}

namespace xxmi {

// What a line names where a sound goes: a [Sound*] section, or a pool element or range that may hold some when the line runs.
struct ParsedSoundTarget {
	BackendObject *sound = nullptr;
	// Set when the name is not a section's, also for a target that was rejected.
	std::optional<ParsedResourceTarget> element;

	bool NamesRange() const { return element && NamesPoolRange(*element); }
};

struct ParsedSoundOperand {
	ParsedSoundTarget target;
	SoundProperty property = SoundProperty::INVALID;
};

bool ParseSoundTarget(ParseEnvironment &environment, const std::wstring &name, const std::wstring *ini_namespace,
		VariableScope *scope, ParsedSoundTarget *out);

// `SoundFoo->position` or `PoolFoo[$i]->position`: where the sound comes from, and the property it is asked for.
bool ParseSoundOperand(ParseEnvironment &environment, const std::wstring &token, const std::wstring *ini_namespace,
		VariableScope *scope, ParsedSoundOperand *out);

}

namespace xxmi {

enum class ShaderTargetEvaluationMode : uint32_t {
	INVALID            = 0b00000000000000000000000000000000,

	SHADER             = 0b00000000000000000000000000000001,

	DCL_CB_MASK        = 0b00000000000000000000000000000010,
	DCL_CB_TYPE        = 0b00000000000000000000000000000100,
	DCL_CB_SIZE        = 0b00000000000000000000000000001000,

	DCL_SRV_MASK       = 0b00000000000000000000000000010000,
	DCL_SRV_TYPE       = 0b00000000000000000000000000100000,
	DCL_SRV_DIMENSION  = 0b00000000000000000000000001000000,
	DCL_SRV_STRIDE     = 0b00000000000000000000000010000000,

	DCL_CB_SLOT_COUNT  = 0b00000000000000000000000100000000,
	DCL_CB_FIRST_SLOT  = 0b00000000000000000000001000000000,
	DCL_CB_LAST_SLOT   = 0b00000000000000000000010000000000,

	DCL_SRV_SLOT_COUNT = 0b00000000000000000000100000000000,
	DCL_SRV_FIRST_SLOT = 0b00000000000000000001000000000000,
	DCL_SRV_LAST_SLOT  = 0b00000000000000000010000000000000,
};
SENSIBLE_ENUM(ShaderTargetEvaluationMode);

// What a shader reference says in the ini: the pipeline stage letter and what is read of its bound shader.
struct ParsedShaderTarget {
	ShaderTargetEvaluationMode evaluation_mode = ShaderTargetEvaluationMode::SHADER;
	wchar_t shader_type = L'\0';
	ParsedMemberArgs member_args;
};

}

namespace xxmi {

// A pipeline stage ("vs", "hs", "ds", "gs", "ps", "cs") with an optional "->member" suffix.
// Fills out as it recognises the text, so a failed parse leaves what it got through.
bool ParseShaderTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedShaderTarget *out);

}

namespace xxmi {

// Fills out as it recognises the text, so a failed parse leaves what it got through.
// "null" is a target only as a source; false when the text is not a filter or a member suffix is malformed.
bool ParseFilterTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedFilterTarget *out);

}

namespace xxmi {

// What a custom resource or pool target stands for while parsing:
// a pool resolves to the template its elements copy.
BackendResource *CustomResourceOf(const ParsedResourceTarget &target, ParseEnvironment &environment);

// The flags a destination needs of what is bound to it. False for a type that cannot be a destination.
bool UsageNeededBy(const ParsedResourceTarget &dst, ParseEnvironment &environment, ResourceUsageFlags *out);

}

namespace xxmi {

enum class ScissorSide : uint32_t { Left, Top, Right, Bottom };

struct ScissorToken {
	unsigned index = 0;
	ScissorSide side = ScissorSide::Left;
};

// Matches the indexed form, e.g. `scissor0_top`, for an index below count:
// the unindexed `scissor_top` is a plain keyword.
bool ParseScissorToken(const std::wstring &token, unsigned count, ScissorToken *out);

// The keywords that stand for a constant picked by a suffix: `dxgi_format_*` and `d3d11_bind_*`.
bool ParseConstantKeyword(const std::wstring &token, float *out);

}
