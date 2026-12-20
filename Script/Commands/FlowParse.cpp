#include "Script/Commands/CommandParsers.h"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include "Core/Commands/ScriptCommands.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Values.h"
#include "Core/State/CoreState.h"
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/ParseEnvironment.h"
#include <cwctype>
#include "Script/Commands/CommandSpecs.h"
#include "Script/Ini/IniDocument.h"

namespace xxmi {

// %f prints the tiny floats an @ identity encodes to as 0.000000,
// so values below 0.001 get nine significant digits instead.
std::wstring FormatLogFloat(const float value)
{
	wchar_t buf[64];

	swprintf(buf, std::size(buf), value != 0.0f && fabsf(value) < 0.001f ? L"%.9g" : L"%f", value);

	return buf;
}

bool ParseIniParamOverride(const wchar_t *section, const wchar_t *key, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment)
{
	core::IniParamRef param(-1, core::IniParamComponent::Type::INVALID);

	if (!core::ParseIniParamName(key, &param))
		return false;

	auto command = std::make_unique<ParamOverride>();

	command->expression = ParseCommandExpression(environment, *val, ini_namespace, command_list->scope);
	if (!command->expression)
		return false;

	// Reserve space in IniParams for this variable:
	core_state().config.iniParamsReserved = std::max(core_state().config.iniParamsReserved, param.idx + 1);

	command->slot = param.slot();
	command->ini_line = L"[" + std::wstring(section) + L"] " + std::wstring(key) + L" = " + *val;
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

namespace {

bool DeclareLocalVariable(const wchar_t *section, const std::wstring &name, ScriptProgram *pre_command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment)
{
	ScriptVariable *var = nullptr;

	if (!valid_variable_name(name)) {
		environment.Warn(L"Illegal local variable name:  \"" + name + L"\"\n - [" + section + L"]\n", false);
		return false;
	}

	if (find_local_variable(name, pre_command_list->scope, &var)) {
		// Could allow this at different scope levels, but... no.
		// You can declare local variables of the same name in independent scopes
		// (if {local $tmp} else {local $tmp}),
		// but we won't allow masking a local variable from a parent scope,
		// because that's usually a bug. Choose a different name son.
		environment.Warn(L"Illegal redeclaration of local variable \"" + name + L"\"\n - [" + section + L"]\n", false);
		return false;
	}

	if (find_global_variable(name, ini_namespace, &var)) {
		// Not making this fatal since this could clash between say a global in the d3dx.ini and a local variable in another ini.
		// Just issue a notice in hunting mode and carry on.
		environment.Notice(L"Local \"" + name + L"\" masks a global variable with the same name\n - [" + section + L"]\n");
	}

	pre_command_list->static_vars.emplace_front(name, 0.0f, VariableFlags::NONE);
	pre_command_list->scope->front()[name] = &pre_command_list->static_vars.front();

	return true;
}

// Reads the target of the assignment, declaring it first when the line starts with "local".
// Returns false when the line is rejected; `declared_only` is set for a declaration with nothing to assign.
bool ReadAssignmentTarget(ArgumentReader &args, const bool declare_local, const wchar_t *section, const std::wstring *val,
		ScriptProgram *pre_command_list, const std::wstring *ini_namespace, ParseEnvironment &environment,
		std::wstring &name, bool &declared_only)
{
	declared_only = false;

	if (!declare_local)
		return args.PeekToken(&name, ArgumentReader::PeekMode::Argument) || args.Fail();

	if (!args.GetToken(&name) || !args.ConsumeSeparator(SeparatorMode::Space)
			|| !args.PeekToken(&name, ArgumentReader::PeekMode::Argument))
		return args.Fail();

	// Local variables are shared between pre and post command lists.
	if (!DeclareLocalVariable(section, name, pre_command_list, ini_namespace, environment))
		return false;

	// Declaration without assignment?
	declared_only = val->empty();

	return true;
}

// Variables the user config names,
// but the ini no longer declares as persistent are kept for HandleUnknownPersistentSettings().
void RememberUnknownPersistentSetting(const std::wstring &name, const std::wstring &val)
{
	float value;
	size_t len;

	if (ParseFloatToken(val, value, len))
		RegisterUnknownSetting(name.c_str(), value);
}

}

bool ParseVariableAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val, const std::wstring *raw_line,
		ScriptProgram *command_list, ScriptProgram *pre_command_list, const std::wstring *ini_namespace,
		ParseEnvironment &environment)
{
	std::wstring line = key;

	// Declaration without assignment?
	if (line.empty() && raw_line)
		line = *raw_line;

	const bool declare_local = !line.compare(0, 5, L"local");

	if (!declare_local && line[0] != L'$')
		return false;

	ArgumentReader args(L"variable_assignment", line, section, ini_namespace, pre_command_list->scope, environment);

	std::wstring name;
	bool declared_only;

	if (!ReadAssignmentTarget(args, declare_local, section, val, pre_command_list, ini_namespace, environment, name, declared_only))
		return false;

	if (declared_only)
		return true;

	// Skip variable pool (e.g. `$PoolFoo[0]`).
	if (name.back() == L']')
		return false;

	ScriptVariable *var = nullptr;

	const bool loading_user_config = *ini_namespace == core_state().config.user_config;

	// Persistent user config may only assign variables that are still persistent.
	// Treat variables that lost the "persist" flag since the previous config load as unknown,
	// so their stale values can be handled by HandleUnknownPersistentSettings().
	if (!args.GetVariable(var, false, ArgumentReader::PeekMode::Argument)
		|| (loading_user_config && !(var->flags & VariableFlags::PERSIST)))
	{
		if (loading_user_config)
			RememberUnknownPersistentSetting(name, *val);

		// Report only "locked" variable error for now to avoid `d3dx_user.ini` error spam.
		// TODO: Refactor syntax parsing errors reporting.
		if (var && var->flags & VariableFlags::LOCKED)
			return args.Fail();
		else
			return false;
	}

	auto command = std::make_unique<VariableAssignment>();

	command->var = var;

	command->expression = ParseCommandExpression(environment, *val, ini_namespace, command_list->scope);
	if (!command->expression)
		return false;

	command->ini_line = L"[" + std::wstring(section) + L"] " + line + L" = " + *val;
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

}

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t IF_KEYWORD_LENGTH = 3;
constexpr size_t ELIF_KEYWORD_LENGTH = 5;
constexpr size_t ELSE_IF_KEYWORD_LENGTH = 8;

// The branches are registered before the condition parses, as a failed condition leaves them registered too.
std::unique_ptr<IfCommand> ParseIfWithCondition(const wchar_t *section, const wstring &line, const size_t keyword_length,
		const bool else_if, const wstring *ini_namespace, const ScriptProgram &pre_list, ParseEnvironment &environment)
{
	auto operation = std::make_unique<IfCommand>(section, else_if);
	wstring expression = line.substr(line.find_first_not_of(L" \t", keyword_length));

	environment.RegisterConditionalBranches(*operation);

	operation->expression = ParseCommandExpression(environment, expression, ini_namespace, pre_list.scope);
	if (!operation->expression)
		return nullptr;

	return operation;
}

bool ParseIf(const wchar_t *section, const wstring &line, const wstring *ini_namespace, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	auto operation = ParseIfWithCondition(section, line, IF_KEYWORD_LENGTH, false, ini_namespace, *lists.pre_list, environment);
	if (!operation)
		return false;

	// New scope level to isolate local variables:
	lists.pre_list->scope->emplace_front();

	return AddCommandToList(environment, std::move(operation), lists, section, line.c_str(), nullptr);
}

bool ParseElseIf(const wchar_t *section, const wstring &line, const size_t keyword_length, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	auto operation = ParseIfWithCondition(section, line, keyword_length, true, ini_namespace, *lists.pre_list, environment);
	if (!operation)
		return false;

	// Clear deepest scope level to isolate local variables:
	lists.pre_list->scope->front().clear();

	// "else if" is implemented by nesting another if/endif inside the parent if command's else clause.
	// We add both an else placeholder and a nested IfCommand here, and will fix up the "endif" balance later.
	AddCommandToList(environment, factory.CreateElsePlaceholder(), lists, section, line.c_str(), nullptr);

	return AddCommandToList(environment, std::move(operation), lists, section, line.c_str(), nullptr);
}

bool ParseElse(const wchar_t *section, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	// Clear deepest scope level to isolate local variables:
	lists.pre_list->scope->front().clear();

	return AddCommandToList(environment, factory.CreateElsePlaceholder(), lists, section, L"else", nullptr);
}

bool ParseEndIf(const wchar_t *section, const wstring *ini_namespace, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	if (!CloseConditionalBranches(*lists.pre_list, false) ||
			(lists.post_list && !CloseConditionalBranches(*lists.post_list, true))) {
		WarnAtSection(environment, L"Statement \"endif\" missing \"if\"", section, ini_namespace);
		return false;
	}

	lists.pre_list->scope->pop_front();

	return true;
}

}

bool ParseFlowControlCommand(const wchar_t *section, const wstring &line, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	if (line.starts_with(L"if "))
		return ParseIf(section, line, ini_namespace, lists, environment);
	if (line.starts_with(L"elif "))
		return ParseElseIf(section, line, ELIF_KEYWORD_LENGTH, ini_namespace, lists, environment, factory);
	if (line.starts_with(L"else if "))
		return ParseElseIf(section, line, ELSE_IF_KEYWORD_LENGTH, ini_namespace, lists, environment, factory);
	if (line == L"else")
		return ParseElse(section, lists, environment, factory);
	if (line == L"endif")
		return ParseEndIf(section, ini_namespace, lists, environment);

	return false;
}

}

using std::wstring;

namespace xxmi {

namespace {

bool IsHandling(const wchar_t *key, const wstring &value, const wchar_t *keyword)
{
	return !wcscmp(key, L"handling") && value == keyword;
}

bool AddSkip(const wchar_t *section, const wchar_t *key, const wstring &value, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	// Skip only makes sense in pre command lists, since it needs to run before the original draw call.
	return AddCommandToList(environment, std::make_unique<SkipCommand>(section), PreListDefault(lists), section, key, &value);
}

// Aborts the current command list and any command lists that called it,
// e.g. with checktextureoverride = oD to abort when a specific depth target is in use.
// Unlike skip it defaults to both the pre and post lists.
bool AddAbort(const wchar_t *section, const wchar_t *key, const wstring &value, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	return AddCommandToList(environment, std::make_unique<AbortCommand>(section), lists, section, key, &value);
}

bool AddPreListCommand(std::unique_ptr<ScriptCommand> command, const wchar_t *section, const wchar_t *key,
		const wstring &value, const CommandListTargets &lists, ParseEnvironment &environment)
{
	return AddCommandToList(environment, std::move(command), PreListDefault(lists), section, key, &value);
}

}

bool ParseFixedKeywordCommand(const wchar_t *section, const wchar_t *key, const wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	if (IsHandling(key, value, L"skip"))
		return AddSkip(section, key, value, lists, environment);

	if (IsHandling(key, value, L"abort"))
		return AddAbort(section, key, value, lists, environment);

	if (!wcscmp(key, L"special") && value == L"draw_3dmigoto_overlay")
		return AddPreListCommand(factory.CreateOverlayDraw(section), section, key, value, lists, environment);

	if (value == L"snapshotinitialtextures")
		return AddPreListCommand(factory.CreateSnapshotInitialTextures(), section, key, value, lists, environment);

	if (value == L"restoreinitialtextures")
		return AddPreListCommand(factory.CreateRestoreInitialTextures(), section, key, value, lists, environment);

	return false;
}

}

namespace xxmi {

namespace {

bool StartsWith(const std::wstring &value, const wchar_t *prefix)
{
	return value.rfind(prefix, 0) == 0;
}

// A source that names no command list copies nothing, like "null" does.
bool ReadCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		ParseEnvironment &environment, ExplicitCommandListSection **src)
{
	*src = nullptr;

	if (StartsWith(value, L"null"))
		return true;

	OptionPrefix<ResourceCopyOptions> prefix = ParseOptionPrefix(ResourceCopyOptionNames, value);

	if (prefix.options != ResourceCopyOptions::INVALID && prefix.options != ResourceCopyOptions::REFERENCE)
		WarnAtSection(environment, L"CommandList copy source contains invalid options: \"" + std::wstring(key) + L" = " + value + L"\"",
				section, ini_namespace);

	if (!prefix.rest)
		return false;

	if (!StartsWith(*prefix.rest, L"commandlist"))
		return true;

	*src = FindExplicitCommandList(environment, *prefix.rest, ini_namespace);

	return *src != nullptr;
}

// Overwriting a list that another namespace filled in would too easily break libraries.
bool OverwritesForeignCommands(const ExplicitCommandListSection &dst, const std::wstring &ini_namespace, const ParseEnvironment &environment)
{
	if (dst.command_list.commands.empty() && dst.post_command_list.commands.empty())
		return false;

	std::wstring dst_namespace;

	return environment.SectionNamespace(dst.command_list.ini_section.c_str(), &dst_namespace) && ini_namespace != dst_namespace;
}

}

ExplicitCommandListSection *FindExplicitCommandList(ParseEnvironment &environment, const std::wstring &name,
		const std::wstring *ini_namespace)
{
	std::wstring lowered = name;
	std::transform(lowered.begin(), lowered.end(), lowered.begin(), ::towlower);

	return FindBySectionName(environment, lowered, ini_namespace, nullptr,
			[&environment](const std::wstring &key) { return environment.FindExplicitCommandList(key); });
}

bool ParseRunCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment)
{
	auto command = std::make_unique<RunExplicitCommandList>();

	command->command_list_section = FindExplicitCommandList(environment, value, ini_namespace);
	if (!command->command_list_section)
		return false;

	// With an explicit list the pre and post lists run together,
	// which makes "post run = CommandListFoo" less surprising.
	command->run_pre_and_post_together = lists.explicit_list != nullptr;

	return AddCommandToList(environment, std::move(command), lists, section, key, &value);
}

bool ParseCopyCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	CopyCommandListSpec spec;

	if (!ReadCopySource(section, key, value, ini_namespace, environment, &spec.src))
		return false;

	spec.dst = FindExplicitCommandList(environment, key, ini_namespace);
	if (!spec.dst)
		return false;

	if (spec.src && OverwritesForeignCommands(*spec.dst, *ini_namespace, environment)) {
		WarnAtSection(environment, L"Overriding non-empty CommandList from different namespace is not allowed: \""
				+ std::wstring(key) + L" = " + value + L"\"", section, ini_namespace);
		return false;
	}

	spec.dst->command_list.runtime_populated = true;
	spec.dst->post_command_list.runtime_populated = true;

	return AddCommandToList(environment, factory.CreateCopyCommandList(std::move(spec)), lists, section, key, &value);
}

}

namespace xxmi {

namespace {

PresetOverride *FindNamespacedPreset(ParseEnvironment &environment, const std::wstring &name, const std::wstring &ini_namespace)
{
	const wchar_t *prefix = environment.SectionPrefix(name);

	return prefix ? environment.FindPreset(NamespacedSectionNameLower(prefix, ini_namespace, name)) : nullptr;
}

// The "preset" prefix was optional from the start,
// and each spelling is tried inside the namespace before outside it,
// which is why the lookup does not go through FindBySectionName.
PresetOverride *FindPresetByName(ParseEnvironment &environment, const std::wstring &id, const std::wstring &ini_namespace)
{
	const std::wstring prefixed = L"preset" + id;

	if (PresetOverride *preset = FindNamespacedPreset(environment, prefixed, ini_namespace))
		return preset;

	if (PresetOverride *preset = FindNamespacedPreset(environment, id, ini_namespace))
		return preset;

	if (PresetOverride *preset = environment.FindPreset(prefixed))
		return preset;

	return environment.FindPreset(id);
}

}

bool ParsePresetCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, const bool exclude, ParseEnvironment &environment, CommandFactory &factory)
{
	PresetSpec spec;

	spec.preset = FindPresetByName(environment, value, *ini_namespace);
	if (!spec.preset)
		return false;

	spec.exclude = exclude;

	return AddCommandToList(environment, factory.CreatePreset(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
