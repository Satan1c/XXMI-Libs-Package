#include "AssignmentParse.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

#include "../../Core/Commands/AssignmentCommands.h"
#include "../../Core/Commands/IndexedParamOverride.h"
#include "../../Core/Expressions/Operators.h"
#include "../../Core/State/CoreState.h"
#include "../Expressions/ExpressionParser.h"
#include "../Expressions/IndexedIniParamParser.h"
#include "../Expressions/IndexedIniParamText.h"
#include "ArgumentReader.h"
#include "CommandListInsertion.h"
#include "CompoundError.h"
#include "ExpressionParse.h"
#include "PoolParse.h"

namespace xxmi {

namespace {

// The parsed expression a collapsed Core command owns and evaluates,
// or nullptr once the parser has reported the error:
std::unique_ptr<Expression> ParseAssignmentExpression(ParseEnvironment &environment, const std::wstring *val,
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

#pragma region IndexedIniParams

namespace {

// parse_compound builds "0 + (1)" for "param[0:3] += 1":
// the operator is split off so that a range evaluates the right hand side once,
// and applies the operator to each element.
bool ParseIndexedIniParamValue(IndexedParamOverride &command, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, const CompoundAssignment *compound)
{
	std::unique_ptr<CommandListExpression> expression;

	if (!compound) {
		expression = ParseCommandExpression(environment, *val, ini_namespace, command_list->scope);
		if (!expression)
			return false;
	} else {
		CompoundAssignment bound_target = *compound;
		bound_target.target = L"0";

		expression = ParseCompoundCommandExpression(environment, bound_target, *val, ini_namespace, command_list->scope);
		if (!expression)
			return false;

		command.compound_operator = TakeOperator(expression->evaluatable);
		if (!command.compound_operator) {
			environment.Dire(L"BUG: Compound assignment " + compound->line + L" did not parse to an operator\n");
			return false;
		}
	}

	command.expression = std::move(expression);
	return true;
}

bool ParseIndexedIniParamAssignment(const wchar_t *section, const wchar_t *key, size_t open, std::wstring *val,
		ScriptProgram *command_list, const std::wstring *ini_namespace, ParseEnvironment &environment,
		const CompoundAssignment *compound)
{
	auto command = std::make_unique<IndexedParamOverride>();
	std::wstring error;

	auto parse_bound = [&](const std::wstring &text) {
		std::unique_ptr<CommandListExpression> bound = ParseCommandExpression(environment, text, ini_namespace, command_list->scope);

		return bound ? bound->evaluatable : nullptr;
	};

	if (!ParseIndexedIniParamKey(key, open, parse_bound, command->target, &error)) {
		environment.Warn(error + L": " + key + L"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
		return false;
	}

	if (!ParseIndexedIniParamValue(*command, val, command_list, ini_namespace, environment, compound))
		return false;

	command->target.Reserve();
	command->ini_line = FormatIniLine(section, std::wstring(key) + L" = " + *val, compound);
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

}

#pragma endregion IndexedIniParams

bool ParseIniParamOverride(const wchar_t *section, const wchar_t *key, std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, const CompoundAssignment *compound)
{
	core::IniParamRef param(-1, core::IniParamComponent::Type::INVALID);

	if (size_t open = IndexedIniParamPrefixLength(key))
		return ParseIndexedIniParamAssignment(section, key, open, val, command_list, ini_namespace, environment, compound);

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

#pragma region VariableAssignment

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
		// You can declare local variables of the same name in
		// independent scopes (if {local $tmp} else {local $tmp}), but
		// we won't allow masking a local variable from a parent scope,
		// because that's usually a bug. Choose a different name son.
		environment.Warn(L"Illegal redeclaration of local variable \"" + name + L"\"\n - [" + section + L"]\n", false);
		return false;
	}

	if (find_global_variable(name, ini_namespace, &var)) {
		// Not making this fatal since this could clash between say a
		// global in the d3dx.ini and a local variable in another ini.
		// Just issue a notice in hunting mode and carry on.
		environment.Notice(L"Local \"" + name + L"\" masks a global variable with the same name\n - [" + section + L"]\n");
	}

	pre_command_list->static_vars.emplace_front(name, 0.0f, VariableFlags::NONE);
	pre_command_list->scope->front()[name] = &pre_command_list->static_vars.front();

	return true;
}

// Reads the target of the assignment, declaring it first when the line starts with "local".
// Returns false when the line is rejected; `declared_only` is set for a declaration with nothing to assign.
bool ReadAssignmentTarget(ArgumentReader &args, bool declare_local, const wchar_t *section, const std::wstring *val,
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

// Variables the user config names but the ini no longer declares as persistent are kept for HandleUnknownPersistentSettings().
void RememberUnknownPersistentSetting(const std::wstring &name, const std::wstring &val)
{
	float value;
	size_t len;

	if (ParseFloatToken(val, value, len))
		RegisterUnknownSetting(name.c_str(), value);
}

}

bool ParseVariableAssignment(const wchar_t *section, const wchar_t *key, std::wstring *val, const std::wstring *raw_line,
		ScriptProgram *command_list, ScriptProgram *pre_command_list, const std::wstring *ini_namespace,
		ParseEnvironment &environment, const CompoundAssignment *compound)
{
	std::wstring line = key;

	// Declaration without assignment?
	if (line.empty() && raw_line)
		line = *raw_line;

	bool declare_local = !line.compare(0, 5, L"local");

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

	// The peeked token must be the whole target, or the junk after it would be dropped.
	if (compound && name != compound->target)
		return ReportCompoundError(environment, L"Compound assignment target must be a single variable", compound->line, section, ini_namespace);

	ScriptVariable *var = nullptr;

	bool loading_user_config = *ini_namespace == core_state().config.user_config;

	// Persistent user config may only assign variables that are still persistent.
	// Treat variables that lost the "persist" flag since the previous config load
	// as unknown so their stale values can be handled by HandleUnknownPersistentSettings().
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

#pragma endregion VariableAssignment

#pragma region CompoundAssignment

namespace {

bool ParseCompoundPoolVariableTarget(const wchar_t *section, const CompoundAssignment &compound, std::wstring *rhs,
		ScriptProgram *command_list, const std::wstring *ini_namespace, ParseEnvironment &environment,
		CommandFactory &factory)
{
	std::unique_ptr<ScriptCommand> operation = ParseCompoundPoolVariable(section, compound, *rhs, ini_namespace,
			command_list->scope, environment, factory);
	if (!operation)
		return false;

	return AddCommandToList(environment, std::move(operation), {nullptr, command_list, nullptr, nullptr}, nullptr, nullptr, nullptr);
}

}

// The target's own assignment parser builds the command,
// from the expression "target op (rhs)" that parse_compound assembles.
CompoundAssignmentResult ParseCompoundAssignment(const wchar_t *section, const wchar_t *key, std::wstring *val,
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
	} else if (target[0] == L'$' && target.back() == L']') {
		parsed = ParseCompoundPoolVariableTarget(section, compound, &rhs, command_list, ini_namespace, environment, factory);
	} else if (target[0] == L'$') {
		parsed = ParseVariableAssignment(section, target.c_str(), &rhs, nullptr, command_list, pre_command_list, ini_namespace, environment, &compound);
	} else if (IndexedIniParamPrefixLength(target) || IsIniParamTarget(target)) {
		parsed = ParseIniParamOverride(section, target.c_str(), &rhs, command_list, ini_namespace, environment, &compound);
	} else {
		// Not an assignable target: leave the line to "Unrecognised entry".
		return CompoundAssignmentResult::NOT_COMPOUND;
	}

	return parsed ? CompoundAssignmentResult::PARSED : CompoundAssignmentResult::INVALID;
}

#pragma endregion CompoundAssignment

}
