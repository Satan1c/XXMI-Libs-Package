#include "Core/Expressions/Expressions.h"
#include <limits>
#include <algorithm>

namespace xxmi {

bool optimise_expression(ExpressionNodePtr &root)
{
	ExpressionNodePtr replacement;

	const bool progress = root->optimise(&replacement);

	if (replacement)
		root = replacement;

	return progress;
}

}

namespace xxmi {

bool OperandNode::optimise(ExpressionNodePtr *replacement)
{
	float value;

	if (!static_evaluate(&value, false))
		return false;

	*replacement = std::make_shared<ConstantNode>(value);
	return true;
}

bool ConstantNode::static_evaluate(float *ret, bool)
{
	*ret = value;
	return true;
}

}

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

	if (!constant_value(&static_value))
		return making_progress;

	*replacement = std::make_shared<ConstantNode>(static_value);
	return true;
}

bool OperatorNode::is_random() const
{
	return random || (lhs && lhs->is_random()) || rhs->is_random();
}

}

namespace xxmi {

float CommandListExpression::evaluate(ExecutionContext &context)
{
	return evaluatable->evaluate(&context);
}

float CommandListExpression::evaluate(ExecutionContext *context)
{
	return evaluatable->evaluate(context);
}

bool CommandListExpression::static_evaluate(float *ret, const bool evaluate_variables)
{
	return evaluatable->static_evaluate(ret, evaluate_variables);
}

bool CommandListExpression::constant_value(float *ret)
{
	return evaluatable->constant_value(ret);
}

bool CommandListExpression::optimise()
{
	return optimise_expression(evaluatable);
}

}

namespace xxmi {

static std::wstring lowercase(const std::wstring &name)
{
	std::wstring lower = name;

	for (wchar_t &c : lower)
		c = ascii_tolower(c);

	return lower;
}

bool OperandRegistry::has_keyword(const std::wstring &name) const
{
	return std::ranges::any_of(keywords, [&](const Keyword &keyword) { return keyword.name == name; });
}

void OperandRegistry::add_resolver(const OperandStage stage, const OperandResolver resolver)
{
	resolvers[static_cast<size_t>(stage)].push_back(resolver);
}

void OperandRegistry::add_keyword(const wchar_t *name, const OperandFactory factory, const uint32_t kind)
{
	Keyword keyword{.name = lowercase(name), .factory = factory, .kind = kind};

	if (has_keyword(keyword.name)) {
		duplicates.push_back(keyword.name);
		return;
	}

	keywords.push_back(std::move(keyword));
}

std::shared_ptr<OperandNode> OperandRegistry::resolve(const OperandStage stage, const std::wstring &token, const OperandLookupScope &context) const
{
	for (const OperandResolver resolver : resolvers[static_cast<size_t>(stage)]) {
		if (auto node = resolver(token, context))
			return node;
	}

	if (stage != OperandStage::Keyword)
		return nullptr;

	// Whole-token match, as the base lookup does:
	// a token that is a prefix of a keyword (`resource` of `resource_filter`) must fall through to the targets.
	const std::wstring lower = lowercase(token);
	for (const auto &[name, factory, kind] : keywords) {
		if (name == lower)
			return factory(kind);
	}

	return nullptr;
}

}
