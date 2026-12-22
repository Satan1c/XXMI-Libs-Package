#include "Script/Expressions/ExpressionParser.h"

#include <cwctype>
#include <vector>

#include "Core/Expressions/Expressions.h"
#include "Script/Expressions/ExpressionLexer.h"

namespace xxmi {

namespace {

// Each token can add a level to the tree, which later passes walk recursively:
// the cap keeps a hostile ini line from overflowing the stack or stalling the grouping passes.
// An operand such as `$Pool[<expression>]` parses its index through the registry,
// so the budget is shared by the outermost parse and all the parses nested in it:
// separate budgets would multiply by the nesting limit.
constexpr size_t MAX_EXPRESSION_TOKENS = 512;

constexpr unsigned MAX_EXPRESSION_NESTING = 16;

// The registry callbacks carry no parse state, so both are tracked per thread.
thread_local unsigned expression_nesting = 0;
thread_local size_t expression_tokens = 0;

class NestingGuard {
public:
	NestingGuard()
	{
		if (expression_nesting++ == 0)
			expression_tokens = 0;
	}
	~NestingGuard() { --expression_nesting; }

	NestingGuard(const NestingGuard &) = delete;
	NestingGuard &operator=(const NestingGuard &) = delete;

	[[nodiscard]] static bool too_deep() { return expression_nesting > MAX_EXPRESSION_NESTING; }
};

class OperandToken;

// The parser builds its tree from tokens, then replaces them by nodes in finalise().
class Token {
public:
	size_t pos;
	std::wstring text;

	explicit Token(const size_t pos, std::wstring text = L"") :
		pos(pos), text(std::move(text))
	{}
	virtual ~Token() = default;

	// True for what is, or will become, an operand,
	// which is what adjacent operators bind to.
	[[nodiscard]] virtual bool is_operand() const { return false; }

	// Returns the operand this token reduces to, or null when it needs no reducing.
	virtual std::shared_ptr<OperandToken> finalise() { return nullptr; }
};

using Tokens = std::vector<std::shared_ptr<Token>>;

class OperandToken final : public Token {
public:
	ExpressionNodePtr node;

	OperandToken(const size_t pos, std::wstring text, ExpressionNodePtr node) :
		Token(pos, std::move(text)), node(std::move(node))
	{}

	[[nodiscard]] bool is_operand() const override { return true; }
};

// An operator that has not been bound to its operands yet.
class OperatorToken : public Token {
public:
	using Token::Token;
};

ExpressionNodePtr node_of(const std::shared_ptr<Token> &token)
{
	if (const auto operand = std::dynamic_pointer_cast<OperandToken>(token))
		return operand->node;

	if (const auto reduced = token->finalise())
		return reduced->node;

	return nullptr;
}

// Everything between a pair of parentheses.
class SyntaxTree final : public Token {
public:
	Tokens tokens;

	explicit SyntaxTree(const size_t pos) : Token(pos) {}

	[[nodiscard]] bool is_operand() const override { return true; }

	// A valid tree reduces to one operand, which replaces the tree.
	std::shared_ptr<OperandToken> finalise() override
	{
		for (auto &token : tokens) {
			if (auto reduced = token->finalise())
				token = std::move(reduced);
		}

		if (tokens.empty())
			throw ExpressionSyntaxError(L"Empty expression", 0);

		if (tokens.size() > 1)
			throw ExpressionSyntaxError(L"Unexpected", tokens[1]->pos);

		auto operand = std::dynamic_pointer_cast<OperandToken>(tokens[0]);
		if (!operand)
			throw ExpressionSyntaxError(L"Non-evaluatable", tokens[0]->pos);

		return operand;
	}
};

// Keeps the token text of the operator it came from:
// later passes still match it by pattern, as they always have.
class PendingOperator final : public OperatorToken {
public:
	std::shared_ptr<Token> lhs_tree;
	std::shared_ptr<Token> rhs_tree;
	const OperatorDefinition *definition;

	PendingOperator(std::shared_ptr<Token> lhs, const OperatorToken &token, std::shared_ptr<Token> rhs, const OperatorDefinition *definition) :
		OperatorToken(token), lhs_tree(std::move(lhs)), rhs_tree(std::move(rhs)), definition(definition)
	{}

	[[nodiscard]] bool is_operand() const override { return true; }

	std::shared_ptr<OperandToken> finalise() override
	{
		ExpressionNodePtr lhs;

		if (lhs_tree) {
			lhs = node_of(lhs_tree);
			if (!lhs)
				throw ExpressionSyntaxError(L"BUG: LHS operand invalid", pos);
		}

		ExpressionNodePtr rhs = node_of(rhs_tree);
		if (!rhs)
			throw ExpressionSyntaxError(L"BUG: RHS operand invalid", pos);

		auto node = std::make_shared<OperatorNode>(definition->apply, std::move(lhs), std::move(rhs));

		return std::make_shared<OperandToken>(pos, text, std::move(node));
	}
};

constexpr std::wstring_view operator_tokens[] = {
	// Three character tokens first:
	L"===", L"!==",
	// Two character tokens next:
	L"<<", L">>", L"==", L"!=", L"//", L"<=", L">=", L"&&", L"||", L"**",
	// Single character tokens last:
	L"(", L")", L"!", L"~", L"&", L"|", L"^", L"*", L"/", L"%", L"+", L"-", L"<", L">",
};

uint32_t level_bit(const OperatorLevel level)
{
	return 1u << static_cast<unsigned>(level);
}

// Which precedence passes an operator token needs.
uint32_t operator_mask(const std::wstring_view pattern)
{
	uint32_t mask = 0;

	for (const OperatorDefinition &definition : operator_definitions()) {
		if (pattern == definition.pattern)
			mask |= level_bit(definition.level);
	}

	return mask;
}

std::wstring_view lex_operator(const std::wstring_view remain)
{
	for (const std::wstring_view op : operator_tokens) {
		if (remain.starts_with(op))
			return op;
	}

	return {};
}

// Functions are the named unary operators,
// which only count as operators when applied to a parenthesised argument.
std::wstring_view lex_function(const std::wstring_view remain)
{
	for (const OperatorDefinition &definition : operator_definitions()) {
		if (definition.level != OperatorLevel::Unary || !std::iswalpha(definition.pattern[0]))
			continue;

		const std::wstring_view name = definition.pattern;
		if (remain.size() > name.size() && remain.starts_with(name) && remain[name.size()] == L'(')
			return name;
	}

	return {};
}

std::wstring_view lex_operator_or_function(const std::wstring_view remain)
{
	if (const std::wstring_view op = lex_operator(remain); !op.empty())
		return op;

	return lex_function(remain);
}

struct LexedOperand {
	ExpressionNodePtr node;
	size_t length = 0;
};

// Where a token ends cannot be decided before knowing what it is:
// `vb0->stride` ends the identifier at the arrow,
// while a target may itself contain hyphens, brackets and namespace separators.
// The boundary search therefore stays paired with the registry lookups,
// instead of running as a separate lexing pass.
class OperandLexer {
public:
	OperandLexer(const OperandRegistry &registry, const OperandLookupScope &context) :
		registry(registry), context(context)
	{}

	// `remain` must not begin with whitespace.
	// Throws when nothing matches.
	LexedOperand lex(const std::wstring_view remain, const size_t pos)
	{
		if (std::iswdigit(remain[0]) || remain[0] == L'.')
			return lex_number(remain, pos);

		if (remain[0] == L'$')
			return lex_variable(remain, pos);

		const bool has_prefix = remain[0] == L'@' || remain[0] == L'#';

		if (!has_prefix) {
			if (LexedOperand lexed = lex_identifier(remain); lexed.node)
				return lexed;
		}

		if (LexedOperand lexed = lex_target(remain, has_prefix); lexed.node)
			return lexed;

		// The token still holds the last candidate that was tried.
		throw ExpressionSyntaxError(L"Unrecognised identifier: " + token, pos);
	}

private:
	const OperandRegistry &registry;
	const OperandLookupScope &context;

	// The caller's working token, shared across operands:
	// it carries the candidate into each lookup,
	// and the unrecognised identifier message shows the last one it held.
	std::wstring token;

	// Outside a command list only some operands can be read:
	// one that cannot is skipped, as if it did not match.
	ExpressionNodePtr resolve(const OperandStage stage) const
	{
		std::shared_ptr<OperandNode> node = registry.resolve(stage, token, context);

		if (!node || (!context.scope && !node->allowed_outside_command_list()))
			return nullptr;

		return node;
	}

	LexedOperand lex_number(const std::wstring_view remain, const size_t pos)
	{
		// - Supported inputs: DECIMAL 0.0001, HEX 0x0001, BIN 0b0001.
		// - Must tokenise subtraction operation first.
		// - Static optimisation will merge unary negation.
		// - Special literals (inf, nan, etc) are being parsed last.
		float value;
		size_t length = remain.size();

		if (!ParseFloatToken(remain, value, length))
			throw ExpressionSyntaxError(L"Float not recognized: " + std::wstring(remain), pos);

		token.assign(remain.substr(0, length));
		return {.node = std::make_shared<ConstantNode>(value), .length = length};
	}

	LexedOperand lex_variable(const std::wstring_view remain, const size_t pos)
	{
		size_t pool_length = 0;

		if (remain.size() >= 6 && remain.starts_with(L"$pool")) {
			// More loose pool variable identifier match with hyphens, brackets and UTF-8.
			// Allows strings like `$Pool\path like\namespace\chars_UTF-8[$index]`.
			if ((pool_length = FindResourceCopyTargetTokenEnd(remain, 1))) {
				token.assign(remain.substr(0, pool_length));

				if (const ExpressionNodePtr node = resolve(OperandStage::Target))
					return {.node = node, .length = pool_length};
			}
		}

		if (const size_t variable_length = FindVariableTokenEnd(remain, 1)) {
			token.assign(remain.substr(0, variable_length));

			if (const ExpressionNodePtr node = resolve(OperandStage::Variable))
				return {.node = node, .length = variable_length};
		}

		if (pool_length && HasPoolIndexRange(remain.substr(0, pool_length)))
			throw ExpressionSyntaxError(POOL_VARIABLE_RANGE_ERROR + std::wstring(remain.substr(0, pool_length)), pos);

		throw ExpressionSyntaxError(L"Variable not recognized: " + std::wstring(remain), pos);
	}

	LexedOperand lex_identifier(const std::wstring_view remain)
	{
		size_t length = FindIdentifierTokenEnd(remain, 0, OptionalChars::NONE);

		// Do not match identifiers followed by `->` (e.g. `vb0->stride`).
		if (length && length + 1 < remain.size() && remain[length] == '-' && remain[length + 1] == '>')
			length = 0;

		if (!length)
			return {};

		token.assign(remain.substr(0, length));

		// Slots without hyphen (e.g. `ib`, `vb0`).
		// Ini params (e.g. `x`, `y0`, `z128`).
		// Keyword getters (e.g. `TIME`, `INDEX_COUNT`).
		for (const OperandStage stage : {OperandStage::Slot, OperandStage::IniParam, OperandStage::Keyword}) {
			if (const ExpressionNodePtr node = resolve(stage))
				return {.node = node, .length = length};
		}

		// Special float (e.g. `inf`, `NaN`). Hyphen before `inf` is handled by operator.
		float value;
		if (ParseFloatToken(remain, value, length)) {
			token.assign(remain.substr(0, length));
			return {.node = std::make_shared<ConstantNode>(value), .length = length};
		}

		// Scissor (e.g. `scissor0_top`).
		if (const ExpressionNodePtr node = resolve(OperandStage::Scissor))
			return {.node = node, .length = length};

		return {};
	}

	// More loose match with hyphens, brackets and UTF-8.
	// Allows strings like `Pool\path like\namespace\chars_UTF-8[$index]->Call($PoolFoo[$index], 1)`.
	LexedOperand lex_target(const std::wstring_view remain, const bool has_prefix)
	{
		const size_t length = FindResourceCopyTargetTokenEnd(remain, has_prefix ? 1 : 0);

		if (!length)
			return {};

		token.assign(remain.substr(0, length));

		// Custom resource, pool or other target (e.g. `ResourceFoo`, `PoolFoo`, `cs-cb0`, `ib`),
		// then Filter section value getters (e.g. `FilterA`),
		// then Sound properties (e.g. `SoundFoo->Position`).
		for (const OperandStage stage : {OperandStage::Target, OperandStage::Filter, OperandStage::Sound}) {
			if (const ExpressionNodePtr node = resolve(stage))
				return {.node = node, .length = length};
		}

		// Must be attempted after target, otherwise it'll win over slots (e.g. `vs` over `vs-cb0`).
		if (!has_prefix) {
			if (const ExpressionNodePtr node = resolve(OperandStage::Shader))
				return {.node = node, .length = length};
		}

		return {};
	}
};

void count_token(const size_t pos)
{
	if (++expression_tokens > MAX_EXPRESSION_TOKENS)
		throw ExpressionSyntaxError(L"Expression has too many tokens", pos);
}

void tokenise(const std::wstring &expr, SyntaxTree &tree, OperandLexer &lexer, uint32_t &mask)
{
	size_t pos = 0;
	bool last_was_operand = false;

	while (true) {
		pos = expr.find_first_not_of(L" \t", pos);
		if (pos == std::wstring::npos)
			return;

		// A suffix view of `expr` is still null-terminated,
		// which the wcstof fallback in ParseFloatToken relies on.
		const std::wstring_view remain = std::wstring_view(expr).substr(pos);

		if (const std::wstring_view op = lex_operator_or_function(remain); !op.empty()) {
			mask |= operator_mask(op);
			tree.tokens.push_back(std::make_shared<OperatorToken>(pos, std::wstring(op)));
			count_token(pos);
			pos += op.size();
			last_was_operand = false;
			continue;
		}

		auto [node, length] = lexer.lex(remain, pos);
		tree.tokens.push_back(std::make_shared<OperandToken>(pos, std::wstring(remain.substr(0, length)), node));
		count_token(pos);

		if (last_was_operand)
			throw ExpressionSyntaxError(L"Unexpected identifier", pos);

		pos += length;
		last_was_operand = true;
	}
}

void group_parenthesis(SyntaxTree &tree)
{
	Tokens::iterator i;

	for (i = tree.tokens.begin(); i != tree.tokens.end(); ++i) {
		const auto *const rbracket = dynamic_cast<OperatorToken *>(i->get());

		if (!rbracket || rbracket->text != L")")
			continue;

		auto l = i;
		bool grouped = false;

		while (l != tree.tokens.begin()) {
			--l;

			const auto *lbracket = dynamic_cast<OperatorToken *>(l->get());

			if (lbracket && lbracket->text == L"(") {
				auto inner = std::make_shared<SyntaxTree>(lbracket->pos);

				// Everything strictly between '(' and ')'.
				inner->tokens.assign(std::next(l), i);

				// Erase '(' through ')', then put the grouped tree in their place.
				i = tree.tokens.erase(l, std::next(i));
				i = tree.tokens.insert(i, std::move(inner));

				grouped = true;
				break;
			}
		}

		if (!grouped)
			throw ExpressionSyntaxError(L"Unmatched )", rbracket->pos);
	}

	for (i = tree.tokens.begin(); i != tree.tokens.end(); ++i) {
		const auto *lbracket = dynamic_cast<OperatorToken *>(i->get());

		if (lbracket && lbracket->text == L"(")
			throw ExpressionSyntaxError(L"Unmatched (", lbracket->pos);
	}
}

// The operators of one precedence level.
struct Pass {
	std::vector<const OperatorDefinition *> definitions;
	bool right_associative = false;
	bool unary = false;
};

Tokens::iterator transform_token(SyntaxTree &tree, Tokens::iterator i, const Pass &pass)
{
	const auto token = std::dynamic_pointer_cast<OperatorToken>(*i);

	if (!token)
		return i;

	for (const OperatorDefinition *definition : pass.definitions) {
		if (token->text != definition->pattern)
			continue;

		const bool has_lhs = i > tree.tokens.begin() && (*(i - 1))->is_operand();
		const bool has_rhs = i < tree.tokens.end() - 1 && (*(i + 1))->is_operand();

		if (pass.unary) {
			// The LHS must *not* be an operand,
			// so unary +/- do not trump binary addition/subtraction.
			if (has_rhs && !has_lhs) {
				auto op = std::make_shared<PendingOperator>(nullptr, *token, *(i + 1), definition);

				i = tree.tokens.erase(i, i + 2);
				i = tree.tokens.insert(i, std::move(op));
				break;
			}
		} else if (has_lhs && has_rhs) {
			auto op = std::make_shared<PendingOperator>(*(i - 1), *token, *(i + 1), definition);

			i = tree.tokens.erase(i - 1, i + 2);
			i = tree.tokens.insert(i, std::move(op));
			break;
		}
	}

	return i;
}

void transform_right_associative(SyntaxTree &tree, const Pass &pass)
{
	// Unary operators start at the second from the right.
	// Binary ones also skip the leftmost token, which can only be an operand.
	// The bound is re-read each time: the transform resizes the tokens.
	const ptrdiff_t skipped_at_end = pass.unary ? 0 : 1;

	for (auto rit = tree.tokens.rbegin() + 1; rit < tree.tokens.rend() - skipped_at_end; ++rit) {
		// C++ gotcha: reverse_iterator::base() points to the *next* element
		const auto i = transform_token(tree, rit.base() - 1, pass);
		rit = std::reverse_iterator(i + 1);
	}
}

void transform_left_associative(SyntaxTree &tree, const Pass &pass)
{
	// Skips the first and last tokens as they must be operands,
	// which saves the bounds checks.
	for (auto i = tree.tokens.begin() + 1; i < tree.tokens.end() - 1; ++i)
		i = transform_token(tree, i, pass);
}

void transform_visit(SyntaxTree &tree, const Pass &pass)
{
	if (tree.tokens.empty())
		throw ExpressionSyntaxError(L"Expression inside parentheses must not be empty", 0);

	if (pass.right_associative)
		transform_right_associative(tree, pass);
	else if (pass.unary)
		throw ExpressionSyntaxError(L"FIXME: Implement left-associative unary operators", 0);
	else
		transform_left_associative(tree, pass);
}

// Trees nest through both syntax trees and pending operators,
// whose operands are stored apart from the tokens.
void transform_recursive(Token *tree, const Pass &pass)
{
	if (!tree)
		return;

	if (auto *syntax_tree = dynamic_cast<SyntaxTree *>(tree)) {
		for (const auto &token : syntax_tree->tokens)
			transform_recursive(token.get(), pass);

		transform_visit(*syntax_tree, pass);
		return;
	}

	if (const auto *const op = dynamic_cast<PendingOperator *>(tree)) {
		transform_recursive(op->lhs_tree.get(), pass);
		transform_recursive(op->rhs_tree.get(), pass);
	}
}

Pass make_pass(const OperatorLevel level)
{
	Pass pass;

	pass.unary = level == OperatorLevel::Unary;
	pass.right_associative = pass.unary || level == OperatorLevel::Exponent;

	for (const OperatorDefinition &definition : operator_definitions()) {
		if (definition.level == level)
			pass.definitions.push_back(&definition);
	}

	return pass;
}

void transform_operators(SyntaxTree &tree, const uint32_t mask)
{
	for (unsigned level = 0; level <= static_cast<unsigned>(OperatorLevel::Or); level++) {
		if (mask & level_bit(static_cast<OperatorLevel>(level)))
			transform_recursive(&tree, make_pass(static_cast<OperatorLevel>(level)));
	}
}

}

ExpressionParseResult ParseExpression(const std::wstring &expression, const OperandRegistry &registry, const OperandLookupScope &context)
{
	ExpressionParseResult result;
	const NestingGuard nesting;

	if (NestingGuard::too_deep()) {
		result.error = L"Expressions are nested too deeply";
		return result;
	}

	try {
		SyntaxTree tree(0);
		OperandLexer lexer(registry, context);
		uint32_t mask = 0;

		tokenise(expression, tree, lexer, mask);
		group_parenthesis(tree);
		transform_operators(tree, mask);

		result.node = tree.finalise()->node;
	} catch (const ExpressionSyntaxError &e) {
		result.error = e.msg;
		result.error_pos = e.pos;
	}

	return result;
}

}
