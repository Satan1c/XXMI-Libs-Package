#include "Script/Commands/CommandParsers.h"
#include <cwchar>
#include "Script/Commands/CommandSpecs.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Script/Commands/TargetParse.h"
#include <algorithm>
#include <string_view>
#include "Core/State/CoreState.h"

using std::wstring;

namespace xxmi {

namespace {

struct DrawForm {
	const wchar_t *key;
	DrawCommandType type;
	size_t argument_count;
	bool indirect;
};

constexpr DrawForm kDrawForms[] = {
	{L"draw", DrawCommandType::DRAW, 2, false},
	{L"drawauto", DrawCommandType::DRAW_AUTO, 0, false},
	{L"drawindexed", DrawCommandType::DRAW_INDEXED, 3, false},
	{L"drawindexedinstanced", DrawCommandType::DRAW_INDEXED_INSTANCED, 5, false},
	{L"drawinstanced", DrawCommandType::DRAW_INSTANCED, 4, false},
	{L"dispatch", DrawCommandType::DISPATCH, 3, false},
	{L"drawindexedinstancedindirect", DrawCommandType::DRAW_INDEXED_INSTANCED_INDIRECT, 1, true},
	{L"drawinstancedindirect", DrawCommandType::DRAW_INSTANCED_INDIRECT, 1, true},
	{L"dispatchindirect", DrawCommandType::DISPATCH_INDIRECT, 1, true},
};

// A value that stands in for the arguments: "draw = auto" takes the counts from the call being replaced.
struct DrawKeyword {
	const wchar_t *key;
	const wchar_t *value;
	DrawCommandType type;
};

constexpr DrawKeyword kDrawKeywords[] = {
	{L"draw", L"from_caller", DrawCommandType::FROM_CALLER},
	{L"draw", L"auto", DrawCommandType::AUTO_VERTEX_COUNT},
	{L"drawindexed", L"auto", DrawCommandType::AUTO_INDEX_COUNT},
	{L"drawindexedinstanced", L"auto", DrawCommandType::AUTO_INDEX_INSTANCE_COUNT},
};

const DrawForm *FindForm(const wchar_t *key)
{
	for (const DrawForm &form : kDrawForms)
		if (!wcscmp(key, form.key))
			return &form;

	return nullptr;
}

DrawCommandType FindKeyword(const wchar_t *key, const wstring &value)
{
	for (const DrawKeyword &keyword : kDrawKeywords)
		if (!wcscmp(key, keyword.key) && value == keyword.value)
			return keyword.type;

	return DrawCommandType::INVALID;
}

bool AddIndirectArgsFlag(const ParsedResourceTarget &buffer, const wchar_t *section, const wstring *ini_namespace,
		ParseEnvironment &environment)
{
	BackendResource *resource = CustomResourceOf(buffer, environment);
	if (!resource)
		return false;

	ResourceUsageFlags needed;
	needed.misc = ResourceMiscFlags::DRAWINDIRECT_ARGS;

	if (resource->AddUsageFlags(needed))
		return true;

	WarnAtSection(environment,
			L"To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'",
			section, ini_namespace);

	return false;
}

// The buffer comes first, up to the first comma; start receives the position of the arguments behind it.
bool ParseIndirectBuffer(const wchar_t *section, const wstring *ini_namespace, VariableScope *scope, const wstring &value,
		ParseEnvironment &environment, DrawSpec &spec, size_t *start)
{
	const size_t end = value.find(L',');
	if (end == wstring::npos)
		return false;

	wstring text = value.substr(0, end);
	ParsedResourceTarget buffer;
	if (!ParseResourceTarget(text.c_str(), true, ini_namespace, scope, true, false, environment, &buffer))
		return false;

	if (buffer.spec.pool_match) {
		environment.Warn(L"Pool->Match(x) cannot be an indirect argument buffer" + environment.LineSuffix(ini_namespace), false);
		return false;
	}

	if (buffer.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE
			&& !AddIndirectArgsFlag(buffer, section, ini_namespace, environment))
		return false;

	spec.indirect_buffer = std::move(buffer);
	*start = end + 1;

	return true;
}

// Exactly argument_count comma separated expressions.
bool ParseArguments(const wstring &value, size_t start, size_t argument_count, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, DrawSpec &spec)
{
	for (size_t i = 0; i < argument_count; i++) {
		const size_t end = value.find(L',', start);

		spec.args[i] = ParseCommandExpression(environment, value.substr(start, end - start), ini_namespace, scope);
		if (!spec.args[i])
			return false;

		if (end == wstring::npos)
			return i + 1 == argument_count;

		start = end + 1;
	}

	return false;
}

bool ParseDrawSpec(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, DrawSpec &spec)
{
	spec.type = FindKeyword(key, value);
	if (spec.type != DrawCommandType::INVALID)
		return true;

	const DrawForm *form = FindForm(key);
	if (!form)
		return false;

	spec.type = form->type;

	size_t start = 0;
	if (form->indirect && !ParseIndirectBuffer(section, ini_namespace, scope, value, environment, spec, &start))
		return false;

	if (!form->argument_count)
		return true;

	return ParseArguments(value, start, form->argument_count, ini_namespace, scope, environment, spec);
}

}

bool ParseDrawCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	DrawSpec spec;
	if (!ParseDrawSpec(section, key, value, ini_namespace, lists.pre_list->scope, environment, spec))
		return false;

	spec.section = section;

	return AddCommandToList(environment, factory.CreateDraw(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}

namespace xxmi {

namespace {

// The name ends up in file names, so the characters Windows reserves for paths are replaced.
std::wstring DumpTargetName(const wchar_t *section, const std::wstring &target)
{
	constexpr std::wstring_view reserved = L"<>:\"/\\|?*";

	std::wstring name = L"[" + std::wstring(section) + L"]-" + target;
	std::replace_if(name.begin(), name.end(), [reserved](const wchar_t c) { return reserved.find(c) != std::wstring_view::npos; }, L'_');

	return name;
}

}

bool ParseFrameAnalysisOptionsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	FrameAnalysisOptionsSpec spec;

	spec.options = ParseOptionString(environment, FrameAnalysisOptionNames, value);

	return AddCommandToList(environment, factory.CreateFrameAnalysisOptions(std::move(spec)), PreListDefault(lists), section, key, &value);
}

bool ParseFrameAnalysisDumpCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	FrameAnalysisDumpSpec spec;
	std::optional<std::wstring> target;

	spec.options = ParseOptionString(environment, FrameAnalysisOptionNames, value, &target);
	if (!target)
		return false;

	if (!ParseResourceTarget(target->c_str(), true, ini_namespace, lists.pre_list->scope, true, true, environment, &spec.target))
		return false;

	// A whole pool has no resource of its own to dump, only its elements do.
	if (spec.target.spec.type == ResourceCopyTargetType::POOL
			&& spec.target.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE) {
		environment.Warn(L"dump needs a pool element or a pool range: " + *target + L"\n", false);
		return false;
	}

	spec.target_name = DumpTargetName(section, *target);

	return AddCommandToList(environment, factory.CreateFrameAnalysisDump(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}

namespace xxmi {

bool ParseCheckTextureOverrideCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	CheckTextureOverrideSpec spec;

	// Parsed like the targets of texture filtering and resource copying.
	if (!ParseResourceTarget(value.c_str(), true, ini_namespace, lists.pre_list->scope, true, true, environment, &spec.target))
		return false;

	// A whole pool has no resource of its own to check, only its elements do.
	if (spec.target.spec.type == ResourceCopyTargetType::POOL && !spec.target.spec.IsRange()) {
		environment.Warn(L"checktextureoverride needs a pool element or a pool range: " + value + L"\n", false);
		return false;
	}

	if (lists.explicit_list)
		spec.run_pre_and_post_together = true;
	else if (lists.post_list)
		core_state().config.implicit_post_checktextureoverride_used = true;

	return AddCommandToList(environment, factory.CreateCheckTextureOverride(std::move(spec)), lists, section, key, &value);
}

}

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
