// Include before util.h or any header that includes it,
// to get the pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandListAssignmentParse.h"
#include "../../../Core/Commands/IndexedParamOverride.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Script/Expressions/IndexedIniParamParser.h"
#include "../../../Script/Expressions/IndexedIniParamText.h"

#pragma region IndexedIniParams

// parse_compound builds "0 + (1)" for "param[0:3] += 1":
// the operator is split off so that a range evaluates the right hand side once,
// and applies the operator to each element.
static bool ParseIndexedIniParamValue(xxmi::IndexedParamOverride &command, const wstring *val,
		CommandList *command_list, const wstring *ini_namespace, const xxmi::CompoundAssignment *compound)
{
	auto expression = std::make_unique<CommandListExpression>();

	if (!compound) {
		if (!expression->parse(val, ini_namespace, command_list->scope))
			return false;
	} else {
		const wstring placeholder = L"0";

		if (!expression->parse_compound(&placeholder, &compound->op, val, ini_namespace, command_list->scope))
			return false;

		command.compound_operator = xxmi::TakeOperator(expression->evaluatable);
		if (!command.compound_operator) {
			LogOverlayW(LOG_DIRE, L"BUG: Compound assignment %ls did not parse to an operator\n", compound->line.c_str());
			return false;
		}
	}

	command.expression = std::move(expression);
	return true;
}

bool ParseIndexedIniParamAssignment(const wchar_t *section, const wchar_t *key, size_t open,
		wstring *val, CommandList *command_list, const wstring *ini_namespace,
		const xxmi::CompoundAssignment *compound)
{
	auto command = std::make_unique<xxmi::IndexedParamOverride>();
	wstring error;

	auto parse_bound = [&](const wstring &text) {
		CommandListExpression bound;

		return bound.parse(&text, ini_namespace, command_list->scope) ? bound.evaluatable : nullptr;
	};

	if (!xxmi::ParseIndexedIniParamKey(key, open, parse_bound, command->target, &error)) {
		LogOverlayW(LOG_WARNING, L"%ls: %ls\n - [%ls] @ [%ls]\n", error.c_str(), key, section, ini_namespace->c_str());
		return false;
	}

	if (!ParseIndexedIniParamValue(*command, val, command_list, ini_namespace, compound))
		return false;

	command->target.Reserve();
	command->ini_line = format_ini_line(section, wstring(key) + L" = " + *val, compound);
	command->format_value = FormatLogFloat;
	command_list->commands.push_back(std::move(command));
	return true;
}

#pragma endregion IndexedIniParams

#pragma region CompoundAssignment

static bool parse_compound_pool_variable(const wchar_t *section, const xxmi::CompoundAssignment &compound,
		wstring *rhs, CommandList *command_list, const wstring *ini_namespace)
{
	// As in ParseCommandListResourceCopyTargetDirective,
	// an unresolved pool variable still parses as VARIABLE,
	// and parse_pool_variable_operation rejects or records it:
	ResourceCopyTarget dst;
	if (!dst.ParseTarget(compound.target.c_str(), false, ini_namespace, command_list->scope, true, true)
		&& dst.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE)
		return log_compound_error(L"Unknown compound assignment target", compound.line, section, ini_namespace);

	if (dst.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE)
		return log_compound_error(L"Compound assignment target must be a single pool variable, not [*] or a range", compound.line, section, ini_namespace);

	CommandListCommand *operation = parse_pool_variable_operation(section, dst, rhs, command_list, ini_namespace, compound.target.c_str(), &compound);
	if (!operation)
		return false;

	operation->ini_line = L"[" + wstring(section) + L"] " + compound.line;
	finalise_command(operation);
	command_list->commands.push_back(std::shared_ptr<CommandListCommand>(operation));
	return true;
}

static bool is_ini_param_target(const wstring &target)
{
	xxmi::core::IniParamRef param(-1, xxmi::core::IniParamComponent::Type::INVALID);

	return xxmi::IsSingleToken(target) && xxmi::core::ParseIniParamName(target.c_str(), &param);
}

// $x += 1, x0 *= 2, $PoolFoo[$i] |= 4 and every other binary operator.
// The target's own assignment parser builds the command,
// from the expression "target op (rhs)" that parse_compound assembles.
CompoundAssignmentResult ParseCommandListCompoundAssignment(const wchar_t *section,
		const wchar_t *key, wstring *val, const wstring *raw_line,
		CommandList *command_list, CommandList *pre_command_list, CommandList *post_command_list,
		const wstring *ini_namespace)
{
	xxmi::CompoundAssignment compound;
	wstring rhs;

	if (!xxmi::SplitCompoundAssignment(key, *val, compound, rhs))
		return CompoundAssignmentResult::NOT_COMPOUND;

	// Frame analysis log shows the line as written
	// ("$x +" + "= 1" when there is no raw line to take it from):
	compound.line = raw_line ? *raw_line : wstring(key) + L"= " + *val;

	const wstring &target = compound.target;
	bool parsed;
	if (!target.compare(0, 5, L"local")) {
		// Its plain parser would declare the variable and assign the right hand side alone.
		parsed = log_compound_error(L"Compound assignment cannot declare a local variable", compound.line, section, ini_namespace);
	} else if (target[0] == L'$' && !xxmi::IsSingleToken(target)) {
		parsed = log_compound_error(L"Compound assignment target must be a single variable", compound.line, section, ini_namespace);
	} else if (target[0] == L'$' && target.back() == L']') {
		parsed = parse_compound_pool_variable(section, compound, &rhs, command_list, ini_namespace);
	} else if (target[0] == L'$') {
		parsed = ParseCommandListVariableAssignment(section, target.c_str(), &rhs, nullptr, command_list, pre_command_list, post_command_list, ini_namespace, &compound);
	} else if (xxmi::IndexedIniParamPrefixLength(target) || is_ini_param_target(target)) {
		parsed = ParseCommandListIniParamOverride(section, target.c_str(), &rhs, command_list, ini_namespace, &compound);
	} else {
		// Not an assignable target: leave the line to "Unrecognised entry".
		return CompoundAssignmentResult::NOT_COMPOUND;
	}

	return parsed ? CompoundAssignmentResult::PARSED : CompoundAssignmentResult::INVALID;
}

#pragma endregion CompoundAssignment
