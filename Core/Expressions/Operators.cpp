#include "Operators.h"

#include <limits>

#include "OperandNode.h"

namespace xxmi {

float OperatorNode::evaluate(ExecutionContext *context)
{
	if (lhs)
		return apply(lhs->evaluate(context), rhs->evaluate(context));

	return apply(std::numeric_limits<float>::quiet_NaN(), rhs->evaluate(context));
}

bool OperatorNode::static_evaluate(float *ret, const bool evaluate_variables)
{
	float lhs_static = std::numeric_limits<float>::quiet_NaN();
	float rhs_static;

	bool is_static = rhs->static_evaluate(&rhs_static, evaluate_variables);
	if (lhs)
		is_static = lhs->static_evaluate(&lhs_static, evaluate_variables) && is_static;

	if (!is_static)
		return false;

	if (ret)
		*ret = apply(lhs_static, rhs_static);

	return true;
}

std::shared_ptr<OperatorNode> TakeOperator(ExpressionNodePtr &node)
{
	auto op = std::dynamic_pointer_cast<OperatorNode>(node);
	if (!op)
		return nullptr;

	node = op->rhs;
	return op;
}

bool OperatorNode::optimise(ExpressionNodePtr *replacement)
{
	ExpressionNodePtr lhs_replacement;
	ExpressionNodePtr rhs_replacement;
	bool making_progress = false;
	float static_value;

	if (lhs)
		making_progress = lhs->optimise(&lhs_replacement) || making_progress;
	if (rhs)
		making_progress = rhs->optimise(&rhs_replacement) || making_progress;

	if (lhs_replacement)
		lhs = lhs_replacement;
	if (rhs_replacement)
		rhs = rhs_replacement;

	if (!static_evaluate(&static_value, false))
		return making_progress;

	*replacement = std::make_shared<ConstantNode>(static_value);
	return true;
}

}
