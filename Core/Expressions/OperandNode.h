#pragma once

#include "ExpressionNode.h"

namespace xxmi {

// A leaf of the expression tree.
// Backends subclass it for the operands that read their own state.
class OperandNode : public ExpressionNode {
public:
	// Whether the operand can be read outside a command list,
	// where no execution context exists.
	[[nodiscard]] virtual bool allowed_outside_command_list() const { return false; }

	bool static_evaluate(float *, bool = false) override { return false; }

	// Folds into a constant when the operand is statically evaluable.
	bool optimise(ExpressionNodePtr *replacement) override;
};

class ConstantNode final : public OperandNode {
public:
	explicit ConstantNode(const float value) : value(value) {}

	[[nodiscard]] bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *) override { return value; }
	bool static_evaluate(float *ret, bool evaluate_variables = false) override;
	bool optimise(ExpressionNodePtr *) override { return false; }

private:
	float value;
};

}
