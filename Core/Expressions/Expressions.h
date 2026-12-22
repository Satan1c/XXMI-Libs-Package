#pragma once

#include <memory>
#include <span>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "Core/Variables/Variables.h"

namespace xxmi {

class ExecutionContext;

class Expression {
public:
	virtual ~Expression() = default;
	virtual float evaluate(ExecutionContext &context) = 0;
};

}

namespace xxmi {

class ExecutionContext;

// A node of a parsed expression tree.
// The context is null outside a command list (key and preset sections).
class ExpressionNode {
public:
	virtual ~ExpressionNode() = default;

	virtual float evaluate(ExecutionContext *context) = 0;
	virtual bool static_evaluate(float *ret, bool evaluate_variables) = 0;
	virtual bool optimise(std::shared_ptr<ExpressionNode> *replacement) = 0;
};

using ExpressionNodePtr = std::shared_ptr<ExpressionNode>;

// Folds the tree in place, replacing the root when it folds to a constant.
bool optimise_expression(ExpressionNodePtr &root);

}

namespace xxmi {

// A leaf of the expression tree.
// Backends subclass it for the operands that read their own state.
class OperandNode : public ExpressionNode {
public:
	// Whether the operand can be read outside a command list,
	// where no execution context exists.
	[[nodiscard]] virtual bool allowed_outside_command_list() const { return false; }

	bool static_evaluate(float *, bool) override { return false; }

	// Folds into a constant when the operand is statically evaluable.
	bool optimise(ExpressionNodePtr *replacement) override;
};

class ConstantNode final : public OperandNode {
public:
	explicit ConstantNode(const float value) : value(value) {}

	[[nodiscard]] bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *) override { return value; }
	bool static_evaluate(float *ret, bool evaluate_variables) override;
	bool optimise(ExpressionNodePtr *) override { return false; }

private:
	float value;
};

}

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
	bool static_evaluate(float *ret, bool evaluate_variables) override;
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

namespace xxmi {

struct OperandLookupScope {
	const std::wstring *ini_namespace;
	VariableScope *scope;
};

// The kinds of operand token the parser asks for, in the order it asks.
// An earlier stage wins when a token matches in more than one.
enum class OperandStage {
	Variable,
	Slot,
	IniParam,
	Keyword,
	Scissor,
	Target,
	Filter,
	Sound,
	Shader,
	Count,
};

// Returns null when the token is not an operand of this resolver's kind.
using OperandResolver = std::shared_ptr<OperandNode> (*)(const std::wstring &token, const OperandLookupScope &context);

// Builds the operand of a keyword from the kind of its table row.
using OperandFactory = std::shared_ptr<OperandNode> (*)(uint32_t kind);

// A row of a keyword table: constexpr data, one table per operand category.
template <typename Kind>
struct KeywordRow {
	const wchar_t *name;
	Kind kind;
};

// Maps operand names to the nodes that read them.
// Filled by explicit registration before any expression is parsed;
// only the parser consults it, never evaluation.
class OperandRegistry {
public:
	void add_resolver(OperandStage stage, OperandResolver resolver);

	// Matched case-insensitively against a whole token in the Keyword stage.
	void add_keyword(const wchar_t *name, OperandFactory factory, uint32_t kind);

	template <typename Kind, size_t Count>
	void add_keywords(const KeywordRow<Kind> (&rows)[Count], const OperandFactory factory)
	{
		for (const KeywordRow<Kind> &row : rows)
			add_keyword(row.name, factory, static_cast<uint32_t>(row.kind));
	}

	[[nodiscard]] std::shared_ptr<OperandNode> resolve(OperandStage stage, const std::wstring &token, const OperandLookupScope &context) const;

	// Keywords registered twice: the first registration is kept, and the caller reports the rest.
	[[nodiscard]] const std::vector<std::wstring> &duplicate_keywords() const { return duplicates; }

private:
	[[nodiscard]] bool has_keyword(const std::wstring &name) const;

	static constexpr size_t stage_count = static_cast<size_t>(OperandStage::Count);

	struct Keyword {
		std::wstring name;
		OperandFactory factory;
		uint32_t kind;
	};

	std::vector<OperandResolver> resolvers[stage_count];
	std::vector<Keyword> keywords;
	std::vector<std::wstring> duplicates;
};

// Registers the operands that read only Core state:
// variables, time, resolution, hunting, frame analysis and the constants.
void RegisterCoreOperands(OperandRegistry &registry);

}
