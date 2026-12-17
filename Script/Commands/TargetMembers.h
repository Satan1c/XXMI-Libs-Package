#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "../../Core/Expressions/Expression.h"
#include "../../Core/Variables/VariableStorage.h"
#include "BackendObject.h"
#include "FilterTargetSpec.h"
#include "ParseEnvironment.h"

namespace xxmi {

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

// Splits a trailing "(...)" off the target; returns SYNTAX_ERROR when the parenthesis cannot belong to a member call.
IniParserResult ExtractMemberArguments(const wchar_t *target, size_t &length, const wchar_t *&args_start, const wchar_t *&args_end);

bool SuffixEquals(const wchar_t *str, size_t len, const wchar_t *suffix, size_t suffix_len);

bool ParseMemberArguments(const wchar_t *keyword, const std::array<MemberArgType, kMaxMemberArgs> &types,
		const wchar_t *args_start, const wchar_t *args_end, const std::wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, ParsedMemberArgs &out);

// Consumes a "->member" suffix of the target if it names one of members, filling out with its arguments.
template <typename Mode, size_t N>
IniParserResult ParseTargetMember(const MemberInfo<Mode> (&members)[N], const wchar_t *&target, size_t &length,
		std::wstring &temp_target, Mode &evaluation_mode, ParsedMemberArgs &out, const std::wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment)
{
	const wchar_t *args_start = nullptr;
	const wchar_t *args_end = nullptr;

	IniParserResult args_result = ExtractMemberArguments(target, length, args_start, args_end);

	if (args_result == IniParserResult::SYNTAX_ERROR)
		return IniParserResult::SYNTAX_ERROR;

	for (const auto &member : members) {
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

}
