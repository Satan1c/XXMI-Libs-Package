#include "TargetMembers.h"

#include <cwchar>

#include "ArgumentReader.h"
#include "ResourceTargetParse.h"

using std::wstring;

namespace xxmi {

IniParserResult ExtractMemberArguments(const wchar_t *target, size_t &length, const wchar_t *&args_start, const wchar_t *&args_end)
{
	args_start = nullptr;
	args_end = nullptr;

	if (length == 0 || target[length - 1] != L')')
		return IniParserResult::TOKEN_NOT_FOUND;

	const wchar_t *open = wcsrchr(target, L'(');

	if (!open || open <= target)
		return IniParserResult::SYNTAX_ERROR;

	// Remove "(...)" from target.
	args_start = open + 1;
	args_end = target + length - 1;

	length = open - target;

	return IniParserResult::TOKEN_FOUND;
}

bool SuffixEquals(const wchar_t *str, size_t len, const wchar_t *suffix, size_t suffix_len)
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

	ArgumentReader args(keyword, argument_text, L"", ini_namespace, scope, environment);

	for (size_t i = 0; i < num_args; i++) {
		ParsedMemberArg &arg = out[i];

		switch (types[i]) {
		case MemberArgType::String: {
			wstring value;

			if (!args.GetToken(&value, ArgumentReader::PeekMode::Argument))
				return args.Fail();

			arg.constant_string = value;
			arg.type = MemberArgType::String;
			break;
		}

		case MemberArgType::Hash: {
			uint64_t hash;

			if (!args.GetHash(&hash))
				return args.Fail();

			arg.constant_hash = hash;
			arg.type = MemberArgType::Hash;
			break;
		}

		case MemberArgType::Resource: {
			auto resource = std::make_unique<ParsedResourceTarget>();

			if (!args.GetParsedTarget(resource.get(), true, ArgumentReader::PeekMode::Token, false, false))
				return args.Fail();

			arg.resource = std::move(resource);
			arg.type = MemberArgType::Resource;
			break;
		}

		case MemberArgType::Filter: {
			ParsedFilterTarget filter;

			if (!args.GetParsedFilter(&filter, true, ArgumentReader::PeekMode::Token, true))
				return args.Fail();

			arg.filter = std::make_unique<ParsedFilterTarget>(filter);
			arg.type = MemberArgType::Filter;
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
				return args.Fail();
		}
	}

	return args.Finished();
}

}
