#pragma once

#include <span>

#include "ExpressionNode.h"

namespace xxmi {

// Precedence levels, tightest first.
// The parser transforms the operators of one level at a time.
enum class OperatorLevel {
	Unary,
	Exponent,
	Multiplication,
	AddSubtract,
	Shift,
	Relational,
	Equality,
	BitwiseAnd,
	BitwiseXor,
	BitwiseOr,
	And,
	Or,
};

using OperatorFunction = float (*)(float lhs, float rhs);

// A unary operator leaves lhs empty and receives NaN in its place.
// One class for every operator: the function pointer is the only thing that differs.
class OperatorNode final : public ExpressionNode {
public:
	ExpressionNodePtr lhs;
	ExpressionNodePtr rhs;

	OperatorNode(OperatorFunction apply, ExpressionNodePtr lhs, ExpressionNodePtr rhs) :
		lhs(std::move(lhs)), rhs(std::move(rhs)), apply(apply)
	{}

	float evaluate(ExecutionContext *context) override;
	bool static_evaluate(float *ret, bool evaluate_variables = false) override;
	bool optimise(ExpressionNodePtr *replacement) override;

private:
	OperatorFunction apply;
};

struct OperatorDefinition {
	const wchar_t *pattern;
	OperatorLevel level;
	OperatorFunction apply;
};

// Within one level the first matching pattern wins.
std::span<const OperatorDefinition> operator_definitions();

}
