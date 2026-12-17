#include "CommandListExpression.h"

namespace xxmi {

float CommandListExpression::evaluate(ExecutionContext &context)
{
	return evaluatable->evaluate(&context);
}

float CommandListExpression::evaluate(ExecutionContext *context)
{
	return evaluatable->evaluate(context);
}

bool CommandListExpression::static_evaluate(float *ret, bool evaluate_variables)
{
	return evaluatable->static_evaluate(ret, evaluate_variables);
}

bool CommandListExpression::optimise()
{
	return optimise_expression(evaluatable);
}

}
