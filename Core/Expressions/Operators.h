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

	OperatorNode(const OperatorFunction apply, ExpressionNodePtr lhs, ExpressionNodePtr rhs) :
		lhs(std::move(lhs)), rhs(std::move(rhs)), apply(apply)
	{}

	float evaluate(ExecutionContext *context) override;
	bool static_evaluate(float *ret, bool evaluate_variables = false) override;
	bool optimise(ExpressionNodePtr *replacement) override;

	// Applies the operator to values the caller already has:
	// a compound assignment over a range evaluates its right hand side once.
	[[nodiscard]] float combine(const float lhs_value, const float rhs_value) const { return apply(lhs_value, rhs_value); }

private:
	OperatorFunction apply;
};

// Takes the operator apart from its right hand side:
// returns the operator and leaves the right hand side in `node`,
// or returns null and leaves `node` alone when it is no operator.
std::shared_ptr<OperatorNode> TakeOperator(ExpressionNodePtr &node);

struct OperatorDefinition {
	const wchar_t *pattern;
	OperatorLevel level;
	OperatorFunction apply;
};

// Within one level the first matching pattern wins.
std::span<const OperatorDefinition> operator_definitions();

}
