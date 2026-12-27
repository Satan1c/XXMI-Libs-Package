#include "Script/Commands/CommandParsers.h"

#include "Script/Expressions/ExpressionParser.h"

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t SYNTAX_ERROR_CARET_INDENT = 14;

// The caret sits under the character the error points at, in the monospace overlay.
void WarnSyntaxError(ParseEnvironment &environment, const wstring &text, const ExpressionParseResult &result,
		const wstring *ini_namespace)
{
	wstring message = L"Syntax Error: " + text + L"\n";

	// Whether a pool variable range is allowed depends on the target too, which only the whole line shows.
	const bool names_line = result.error.starts_with(POOL_VARIABLE_RANGE_ERROR);

	message += wstring(SYNTAX_ERROR_CARET_INDENT + result.error_pos, L' ') + L"^: " + result.error
			+ (names_line ? environment.LineSuffix(ini_namespace) : L"\n");

	environment.Warn(message, true);
}

std::unique_ptr<CommandListExpression> Finish(ParseEnvironment &environment, const wstring &text,
		ExpressionParseResult &result, const wstring *ini_namespace)
{
	if (!result.node) {
		WarnSyntaxError(environment, text, result, ini_namespace);
		return nullptr;
	}

	auto expression = std::make_unique<CommandListExpression>();
	expression->evaluatable = std::move(result.node);

	return expression;
}

}

std::unique_ptr<CommandListExpression> ParseCommandExpression(ParseEnvironment &environment, const wstring &text,
		const wstring *ini_namespace, VariableScope *scope)
{
	const OperandRegistry *operands = environment.Operands("CommandListExpression::parse");

	if (!operands)
		return nullptr;

	ExpressionParseResult result = ParseExpression(text, *operands, OperandLookupScope{ini_namespace, scope});

	return Finish(environment, text, result, ini_namespace);
}

bool ParseOverrideCondition(ParseEnvironment &environment, const wstring &text, const wstring *ini_namespace,
		ExpressionNodePtr *condition)
{
	// Parsed through CommandListExpression, so that conditions share its grammar.
	const std::unique_ptr<CommandListExpression> expression = ParseCommandExpression(environment, text, ini_namespace, nullptr);

	if (!expression)
		return false;

	*condition = expression->evaluatable;
	return true;
}

std::unique_ptr<CommandListExpression> ParseCompoundCommandExpression(ParseEnvironment &environment,
		const CompoundAssignment &compound, const wstring &rhs, const wstring *ini_namespace, VariableScope *scope)
{
	const OperandRegistry *operands = environment.Operands("CommandListExpression::parse_compound");

	if (!operands)
		return nullptr;

	ExpressionParseResult result = ParseCompoundExpression(compound.target, compound.op, rhs, *operands,
			OperandLookupScope{ini_namespace, scope});

	return Finish(environment, result.error_in_target ? compound.target : rhs, result, ini_namespace);
}

std::unique_ptr<CommandListExpression> ParseCompoundRightHandSide(ParseEnvironment &environment,
		const CompoundAssignment &compound, const wstring &rhs, const wstring *ini_namespace, VariableScope *scope,
		std::shared_ptr<OperatorNode> &compound_operator)
{
	// Parses "0 + (1)" for "$PoolFoo[$i] += 1", which leaves the operator at the root of the tree.
	CompoundAssignment bound_target = compound;
	bound_target.target = L"0";

	std::unique_ptr<CommandListExpression> expression = ParseCompoundCommandExpression(environment, bound_target, rhs, ini_namespace, scope);
	if (!expression)
		return nullptr;

	compound_operator = TakeOperator(expression->evaluatable);
	if (!compound_operator) {
		environment.Dire(L"BUG: Compound assignment " + compound.line + L" did not parse to an operator\n");
		return nullptr;
	}

	return expression;
}

}
