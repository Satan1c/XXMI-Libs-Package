#include "FilterTargetParse.h"

#include <cwchar>
#include <string_view>

#include "../../Core/TextCompare.h"
#include "ResourceTargetParse.h"
#include "SectionLookup.h"
#include "TargetMembers.h"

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

bool ParseFilterTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, VariableScope *scope,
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
