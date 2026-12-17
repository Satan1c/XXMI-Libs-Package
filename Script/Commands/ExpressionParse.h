#pragma once

#include <memory>
#include <string>

#include "../../Core/Expressions/CommandListExpression.h"
#include "ParseEnvironment.h"

namespace xxmi {

// Both return null when the text does not parse, after warning with the syntax error.
std::unique_ptr<CommandListExpression> ParseCommandExpression(ParseEnvironment &environment, const std::wstring &text,
		const std::wstring *ini_namespace, VariableScope *scope);

// The condition of an override keeps the expression tree only;
// the previous one is left alone when the text does not parse.
bool ParseOverrideCondition(ParseEnvironment &environment, const std::wstring &text, const std::wstring *ini_namespace,
		ExpressionNodePtr *condition);

}
