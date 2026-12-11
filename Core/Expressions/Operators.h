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

// A unary operator leaves lhs empty.
class OperatorNode : public ExpressionNode {
public:
	ExpressionNodePtr lhs;
	ExpressionNodePtr rhs;

	OperatorNode(ExpressionNodePtr lhs, ExpressionNodePtr rhs) :
		lhs(std::move(lhs)), rhs(std::move(rhs))
	{}

	float evaluate(ExecutionContext *context) override;
	bool static_evaluate(float *ret, bool evaluate_variables = false) override;
	bool optimise(ExpressionNodePtr *replacement) override;

	virtual float apply(float lhs, float rhs) = 0;
};

struct OperatorDefinition {
	const wchar_t *pattern;
	OperatorLevel level;
	std::shared_ptr<OperatorNode> (*create)(ExpressionNodePtr lhs, ExpressionNodePtr rhs);
};

// Within one level the first matching pattern wins.
std::span<const OperatorDefinition> operator_definitions();

}
