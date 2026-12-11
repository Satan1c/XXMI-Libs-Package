#include "OperandNode.h"

namespace xxmi {

bool OperandNode::optimise(ExpressionNodePtr *replacement)
{
	float value;

	if (!static_evaluate(&value))
		return false;

	*replacement = std::make_shared<ConstantNode>(value);
	return true;
}

bool ConstantNode::static_evaluate(float *ret, bool evaluate_variables)
{
	*ret = value;
	return true;
}

}
