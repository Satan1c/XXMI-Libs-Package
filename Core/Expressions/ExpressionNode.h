#pragma once

#include <memory>

namespace xxmi {

class ExecutionContext;

// A node of a parsed expression tree.
// The context is null outside a command list (key and preset sections).
class ExpressionNode {
public:
	virtual ~ExpressionNode() = default;

	virtual float evaluate(ExecutionContext *context) = 0;
	virtual bool static_evaluate(float *ret, bool evaluate_variables = false) = 0;
	virtual bool optimise(std::shared_ptr<ExpressionNode> *replacement) = 0;
};

using ExpressionNodePtr = std::shared_ptr<ExpressionNode>;

// Folds the tree in place, replacing the root when it folds to a constant.
bool optimise_expression(ExpressionNodePtr &root);

}
