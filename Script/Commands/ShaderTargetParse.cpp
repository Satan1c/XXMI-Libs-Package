#include "ShaderTargetParse.h"

#include <cwchar>

namespace xxmi {

namespace {

constexpr size_t kMinTargetLength = 2;
// The smallest member suffix match is "vs->cb_mask".
constexpr size_t kMinMemberTargetLength = 11;
constexpr size_t kPipelineSlotLength = 2;

IniParserResult ParseShaderMember(const wchar_t *&target, size_t &length, std::wstring &temp_target,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment, ParsedShaderTarget &out)
{
	if (length < kMinMemberTargetLength)
		return IniParserResult::TOKEN_NOT_FOUND;

	static constexpr MemberInfo<ShaderTargetEvaluationMode> members[] = {
		{ L"->cb_mask",         9, ShaderTargetEvaluationMode::DCL_CB_MASK },
		{ L"->cb_type",         9, ShaderTargetEvaluationMode::DCL_CB_TYPE, {{
			MemberArgType::Unsigned, // Slot ID
		}} },
		{ L"->cb_size",         9, ShaderTargetEvaluationMode::DCL_CB_SIZE, {{
			MemberArgType::Unsigned, // Slot ID
		}} },
		{ L"->srv_mask",       10, ShaderTargetEvaluationMode::DCL_SRV_MASK },
		{ L"->srv_type",       10, ShaderTargetEvaluationMode::DCL_SRV_TYPE, {{
			MemberArgType::Unsigned, // Slot ID
		}} },
		{ L"->srv_stride",     12, ShaderTargetEvaluationMode::DCL_SRV_STRIDE, {{
			MemberArgType::Unsigned, // Slot ID
		}} },
		{ L"->cb_last_slot",   14, ShaderTargetEvaluationMode::DCL_CB_LAST_SLOT },
		{ L"->srv_dimension",  15, ShaderTargetEvaluationMode::DCL_SRV_DIMENSION, {{
			MemberArgType::Unsigned, // Slot ID
		}} },
		{ L"->cb_slot_count",  15, ShaderTargetEvaluationMode::DCL_CB_SLOT_COUNT },
		{ L"->cb_first_slot",  15, ShaderTargetEvaluationMode::DCL_CB_FIRST_SLOT },
		{ L"->srv_last_slot",  15, ShaderTargetEvaluationMode::DCL_SRV_LAST_SLOT },
		{ L"->srv_slot_count", 16, ShaderTargetEvaluationMode::DCL_SRV_SLOT_COUNT },
		{ L"->srv_first_slot", 16, ShaderTargetEvaluationMode::DCL_SRV_FIRST_SLOT },
	};

	return ParseTargetMember(members, target, length, temp_target, out.evaluation_mode, out.member_args, ini_namespace,
			scope, environment);
}

bool IsPipelineStageLetter(const wchar_t letter)
{
	switch (letter) {
	case L'v': case L'h': case L'd': case L'g': case L'p': case L'c':
		return true;
	}

	return false;
}

// The whole remaining text is a stage letter followed by "s".
bool ParsePipelineSlot(const wchar_t *target, const size_t length, ParsedShaderTarget &out)
{
	if (length != kPipelineSlotLength || target[1] != L's' || !IsPipelineStageLetter(target[0]))
		return false;

	out.shader_type = target[0];

	return true;
}

}

bool ParseShaderTarget(const wchar_t *target, const bool, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedShaderTarget *out)
{
	if (!target)
		return false;

	size_t length = wcslen(target);

	if (length < kMinTargetLength)
		return false;

	std::wstring temp_target;

	if (ParseShaderMember(target, length, temp_target, ini_namespace, scope, environment, *out) == IniParserResult::SYNTAX_ERROR)
		return false;

	return ParsePipelineSlot(target, length, *out);
}

}
