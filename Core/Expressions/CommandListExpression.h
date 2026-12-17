#pragma once

#include "Expression.h"
#include "ExpressionNode.h"

namespace xxmi {

// A parsed expression as a command or an ini setting holds it.
class CommandListExpression : public Expression {
public:
	ExpressionNodePtr evaluatable;

	float evaluate(ExecutionContext &context) override;
	float evaluate(ExecutionContext *context);
	bool static_evaluate(float *ret, bool evaluate_variables = false);
	// The tree must be set: a parse that failed never produces an expression.
	bool optimise();
};

}
