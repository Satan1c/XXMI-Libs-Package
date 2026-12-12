#pragma once

// An ini param assignment to `param[index]` or `x[row]`, or to a range of them.

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"
#include "../Expressions/Expression.h"
#include "../Expressions/IndexedIniParam.h"
#include "../Expressions/Operators.h"
#include "../State/CoreState.h"

#include <functional>
#include <memory>
#include <string>

namespace xxmi {

class IndexedParamOverride : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	IndexedIniParam target;
	// Set for a compound assignment, where expression is only the right hand side:
	// a range evaluates it once and applies the operator to each element.
	std::shared_ptr<OperatorNode> compound_operator;

	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		int first, last;

		context.ScriptLogLine(ini_line);

		if (!target.Resolve(&context, &first, &last))
			return;

		float value;
		if (!EvaluateIniParamAssignment(*expression, context, &value))
			return;

		float result = value;
		for (int i = first; i <= last; ++i) {
			float &dest = target.At(i);

			result = compound_operator ? compound_operator->combine(dest, value) : value;
			context.update_params |= (dest != result);
			dest = result;
		}

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  ini param override = " + format_value(result) + L"\n").c_str());
	}
};

}
