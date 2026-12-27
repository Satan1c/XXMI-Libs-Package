#include "Script/Commands/CommandParsers.h"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include "Core/Commands/ScriptCommands.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Values.h"
#include "Core/State/CoreState.h"
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/ParseEnvironment.h"
#include <cwctype>
#include <iterator>
#include <optional>
#include "Script/Commands/CommandSpecs.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/IniSettings.h"

namespace xxmi {

namespace {

// The parsed expression a collapsed Core command owns and evaluates,
// or nullptr once the parser has reported the error:
std::unique_ptr<CommandListExpression> ParseAssignmentExpression(ParseEnvironment &environment, const std::wstring *val,
		const std::wstring *ini_namespace, VariableScope *scope, const CompoundAssignment *compound)
{
	if (compound)
		return ParseCompoundCommandExpression(environment, *compound, *val, ini_namespace, scope);

	return ParseCommandExpression(environment, *val, ini_namespace, scope);
}

std::wstring FormatIniLine(const wchar_t *section, const std::wstring &plain_line, const CompoundAssignment *compound)
{
	return L"[" + std::wstring(section) + L"] " + (compound ? compound->line : plain_line);
}

bool IsIniParamTarget(const std::wstring &target)
{
	core::IniParamRef param(-1, core::IniParamComponent::Type::INVALID);

	return IsSingleToken(target) && core::ParseIniParamName(target.c_str(), &param);
}

}

// %f prints the tiny floats an @ identity encodes to as 0.000000,
// so values below 0.001 get nine significant digits instead.
std::wstring FormatLogFloat(const float value)
{
	wchar_t buf[64];

	swprintf(buf, std::size(buf), value != 0.0f && fabsf(value) < 0.001f ? L"%.9g" : L"%f", value);

	return buf;
}

namespace {

// parse_compound builds "0 + (1)" for "param[0:3] += 1":
// the operator is split off so that the command evaluates the index and the right hand side once,
// and applies the operator to each target it finds.
std::unique_ptr<CommandListExpression> ParseSplitAssignmentExpression(ParseEnvironment &environment, const std::wstring *val,
		const std::wstring *ini_namespace, VariableScope *scope, const CompoundAssignment *compound,
		std::shared_ptr<OperatorNode> &compound_operator)
{
	if (!compound)
		return ParseCommandExpression(environment, *val, ini_namespace, scope);

	CompoundAssignment bound_target = *compound;
	bound_target.target = L"0";

	std::unique_ptr<CommandListExpression> expression = ParseCompoundCommandExpression(environment, bound_target, *val, ini_namespace, scope);
	if (!expression)
		return nullptr;

	compound_operator = TakeOperator(expression->evaluatable);
	if (!compound_operator) {
		environment.Dire(L"BUG: Compound assignment " + compound->line + L" did not parse to an operator\n");
		return nullptr;
	}

	return expression;
}

bool IsPoolVariableRange(const std::wstring &val)
{
	return val.starts_with(L'$') && IsPoolIndexRange(val);
}

bool ParseIniParamRangeCopy(const wchar_t *section, const wchar_t *key, const std::wstring *val, IndexedIniParam &&target,
		ScriptProgram *command_list, const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory)
{
	IniParamRangeCopySpec spec;

	if (!ParseRangeCopySource(section, key, *val, ini_namespace, command_list->scope, environment, &spec.src))
		return false;

	target.Reserve();
	spec.target = std::move(target);

	return AddCommandToList(environment, factory.CreateIniParamRangeCopy(std::move(spec)),
			{nullptr, command_list, nullptr, nullptr}, section, key, val);
}

bool ParseIndexedIniParamAssignment(const wchar_t *section, const wchar_t *key, const size_t open, const std::wstring *val,
		ScriptProgram *command_list, const std::wstring *ini_namespace, ParseEnvironment &environment,
		CommandFactory &factory, const CompoundAssignment *compound)
{
	auto command = std::make_unique<IndexedParamOverride>();
	std::wstring error;

	const auto parse_bound = [&](const std::wstring &text) {
		const std::unique_ptr<CommandListExpression> bound = ParseCommandExpression(environment, text, ini_namespace, command_list->scope);

		return bound ? bound->evaluatable : nullptr;
	};

	if (!ParseIndexedIniParamKey(key, open, parse_bound, command->target, &error)) {
		environment.Warn(error + L": " + key + L"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
		return false;
	}

	if (!compound && command->target.last && IsPoolVariableRange(*val))
		return ParseIniParamRangeCopy(section, key, val, std::move(command->target), command_list, ini_namespace, environment, factory);

	command->expression = ParseSplitAssignmentExpression(environment, val, ini_namespace, command_list->scope, compound, command->compound_operator);
	if (!command->expression)
		return false;

	command->target.Reserve();
	command->ini_line = FormatIniLine(section, std::wstring(key) + L" = " + *val, compound);
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

}

bool ParseIniParamOverride(const wchar_t *section, const wchar_t *key, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory,
		const CompoundAssignment *compound)
{
	core::IniParamRef param(-1, core::IniParamComponent::Type::INVALID);

	if (const size_t open = IndexedIniParamPrefixLength(key))
		return ParseIndexedIniParamAssignment(section, key, open, val, command_list, ini_namespace, environment, factory, compound);

	if (!core::ParseIniParamName(key, &param))
		return false;

	auto command = std::make_unique<ParamOverride>();

	command->expression = ParseAssignmentExpression(environment, val, ini_namespace, command_list->scope, compound);
	if (!command->expression)
		return false;

	// Reserve space in IniParams for this variable:
	core_state().config.iniParamsReserved = std::max(core_state().config.iniParamsReserved, param.idx + 1);

	command->slot = param.slot();
	command->ini_line = FormatIniLine(section, std::wstring(key) + L" = " + *val, compound);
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
		ParseEnvironment &environment, const CompoundAssignment *compound)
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

	// The variable keeps its value between runs, so a bare declaration assigns 0 each time.
	const std::wstring zero = L"0";
	if (declared_only)
		val = &zero;

	// Skip variable pool (e.g. `$PoolFoo[0]`).
	if (name.back() == L']')
		return false;

	// The peeked token must be the whole target, or the junk after it would be dropped.
	if (compound && name != compound->target)
		return ReportCompoundError(environment, L"Compound assignment target must be a single variable", compound->line, section, ini_namespace);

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
		else if (compound)
			return ReportCompoundError(environment, L"Unknown compound assignment target", compound->line, section, ini_namespace);
		else
			return false;
	}

	auto command = std::make_unique<VariableAssignment>();

	command->var = var;

	command->expression = ParseAssignmentExpression(environment, val, ini_namespace, command_list->scope, compound);
	if (!command->expression)
		return false;

	command->ini_line = FormatIniLine(section, line + L" = " + *val, compound);
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

namespace {

// $PoolFoo[index], or $PoolFoo->Match(x), which only the pool parser can reject by name.
bool IsPoolVariableTarget(const std::wstring &target)
{
	return target[0] == L'$' && (target.back() == L']' || target.find(L"->match(") != std::wstring::npos);
}

bool ParseCompoundPoolVariableTarget(const wchar_t *section, const CompoundAssignment &compound, const std::wstring *rhs,
		ScriptProgram *command_list, const std::wstring *ini_namespace, ParseEnvironment &environment,
		CommandFactory &factory)
{
	std::unique_ptr<ScriptCommand> operation = ParseCompoundPoolVariable(section, compound, *rhs, ini_namespace,
			command_list->scope, environment, factory);
	if (!operation)
		return false;

	return AddCommandToList(environment, std::move(operation), {nullptr, command_list, nullptr, nullptr}, nullptr, nullptr, nullptr);
}

// An expression that reads a variable is only checked when it runs.
void WarnConstantOutsideRange(CommandListExpression &expression, const core::SoundRange range, const std::wstring &target,
		const wchar_t *section, const std::wstring *ini_namespace, ParseEnvironment &environment)
{
	float value;

	if (!expression.constant_value(&value))
		return;

	const core::SoundClamp clamp = core::clamp_sound_value(value, value, range.low, range.high).clamp;

	if (clamp == core::SoundClamp::NOT_A_NUMBER) {
		WarnAtSection(environment, target + L" is set to something that is not a number, so it keeps its value", section, ini_namespace);
	} else if (clamp == core::SoundClamp::CLAMPED) {
		wchar_t limits[64];
		swprintf(limits, std::size(limits), L"%.8g and %.8g", range.low, range.high);
		WarnAtSection(environment, target + L" must be between " + limits, section, ini_namespace);
	}
}

}

bool ParseSoundPropertyAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory,
		const CompoundAssignment *compound)
{
	ParsedSoundOperand operand;

	if (!ParseSoundOperand(environment, key, ini_namespace, command_list->scope, &operand))
		return false;

	const std::optional<core::SoundRange> range = SettableSoundRange(operand.property);
	if (!range) {
		WarnAtSection(environment, std::wstring(key) + L" can only be read", section, ini_namespace);
		// The line is handled, or the parser would report it as unrecognised too.
		return true;
	}

	// The current value is read from one sound.
	if (compound && operand.target.NamesRange())
		return ReportCompoundError(environment, L"Compound assignment target must be a single sound, not [*] or a range", compound->line, section, ini_namespace);

	std::shared_ptr<OperatorNode> compound_operator;
	std::unique_ptr<CommandListExpression> value = ParseSplitAssignmentExpression(environment, val, ini_namespace, command_list->scope, compound, compound_operator);
	if (!value)
		return false;

	// The right hand side of a compound assignment is not what the property becomes.
	if (!compound)
		WarnConstantOutsideRange(*value, *range, key, section, ini_namespace, environment);

	std::unique_ptr<ScriptCommand> command = factory.CreateSetSoundProperty({.target = std::move(operand.target),
			.property = operand.property, .value = std::move(value), .compound_operator = std::move(compound_operator)});
	command->ini_line = FormatIniLine(section, std::wstring(key) + L" = " + *val, compound);

	return AddCommandToList(environment, std::move(command), {nullptr, command_list, nullptr, nullptr}, nullptr, nullptr, nullptr);
}

// The target's own assignment parser builds the command,
// from the expression "target op (rhs)" that parse_compound assembles.
CompoundAssignmentResult ParseCompoundAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val,
		const std::wstring *raw_line, ScriptProgram *command_list, ScriptProgram *pre_command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory)
{
	CompoundAssignment compound;
	std::wstring rhs;

	if (!SplitCompoundAssignment(key, *val, compound, rhs))
		return CompoundAssignmentResult::NOT_COMPOUND;

	// Frame analysis log shows the line as written
	// ("$x +" + "= 1" when there is no raw line to take it from):
	compound.line = raw_line ? *raw_line : std::wstring(key) + L"= " + *val;

	const std::wstring &target = compound.target;
	bool parsed;
	if (!target.compare(0, 5, L"local")) {
		// Its plain parser would declare the variable and assign the right hand side alone.
		parsed = ReportCompoundError(environment, L"Compound assignment cannot declare a local variable", compound.line, section, ini_namespace);
	} else if (target[0] == L'$' && !IsSingleToken(target)) {
		parsed = ReportCompoundError(environment, L"Compound assignment target must be a single variable", compound.line, section, ini_namespace);
	} else if (IsPoolVariableTarget(target)) {
		parsed = ParseCompoundPoolVariableTarget(section, compound, &rhs, command_list, ini_namespace, environment, factory);
	} else if (target[0] == L'$') {
		parsed = ParseVariableAssignment(section, target.c_str(), &rhs, nullptr, command_list, pre_command_list, ini_namespace, environment, &compound);
	} else if (IndexedIniParamPrefixLength(target) || IsIniParamTarget(target)) {
		parsed = ParseIniParamOverride(section, target.c_str(), &rhs, command_list, ini_namespace, environment, factory, &compound);
	} else if (ParsedSoundOperand sound; ParseSoundOperand(environment, target, ini_namespace, command_list->scope, &sound)) {
		parsed = ParseSoundPropertyAssignment(section, target.c_str(), &rhs, command_list, ini_namespace, environment, factory, &compound);
	} else {
		// Not an assignable target: leave the line to "Unrecognised entry".
		return CompoundAssignmentResult::NOT_COMPOUND;
	}

	return parsed ? CompoundAssignmentResult::PARSED : CompoundAssignmentResult::INVALID;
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

// False when the source is neither a command list nor "null", which stands for no commands.
bool ReadCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		ParseEnvironment &environment, ExplicitCommandListSection **src)
{
	*src = nullptr;

	OptionPrefix<ResourceCopyOptions> prefix = ParseOptionPrefix(ResourceCopyOptionNames, value);

	if (prefix.options != ResourceCopyOptions::INVALID && prefix.options != ResourceCopyOptions::REFERENCE)
		WarnAtSection(environment, L"CommandList copy source contains invalid options: \"" + std::wstring(key) + L" = " + value + L"\"",
				section, ini_namespace);

	if (!prefix.rest)
		return false;

	if (*prefix.rest == L"null")
		return true;

	*src = FindExplicitCommandList(environment, *prefix.rest, ini_namespace);

	return *src != nullptr;
}

// [Constants] is parsed before the lists are filled, so the lines of the section count as well.
bool HasCommands(const ExplicitCommandListSection &list, const std::wstring &list_section)
{
	if (!list.command_list.commands.empty() || !list.post_command_list.commands.empty())
		return true;

	IniSectionVector *lines = nullptr;
	GetIniSection(&lines, list_section);

	return !lines->empty();
}

// Overwriting a list that another namespace filled in would too easily break libraries.
bool OverwritesForeignCommands(const ExplicitCommandListSection &dst, const std::wstring &dst_section,
		const std::wstring &ini_namespace, const ParseEnvironment &environment)
{
	if (!HasCommands(dst, dst_section))
		return false;

	std::wstring dst_namespace;

	return environment.SectionNamespace(dst_section.c_str(), &dst_namespace) && ini_namespace != dst_namespace;
}

}

ExplicitCommandListSection *FindExplicitCommandList(ParseEnvironment &environment, const std::wstring &name,
		const std::wstring *ini_namespace, std::wstring *matched_key)
{
	std::wstring lowered = name;
	std::transform(lowered.begin(), lowered.end(), lowered.begin(), ::towlower);

	return FindBySectionName(environment, lowered, ini_namespace, matched_key,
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

	std::wstring dst_section;
	spec.dst = FindExplicitCommandList(environment, key, ini_namespace, &dst_section);
	if (!spec.dst)
		return false;

	if (spec.src && OverwritesForeignCommands(*spec.dst, dst_section, *ini_namespace, environment)) {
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
