// Expression grammar: precedence, associativity, edge arithmetic,
// constant folding and parse errors, through the same registry the backends fill.
#include "Core/Expressions/Expressions.h"
#include "Core/State/CoreState.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Expressions/ExpressionParser.h"
#include "tests/test_support.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <string>

using namespace xxmi;

static CoreState &state = core_state();

static OperandRegistry registry;

static ExpressionParseResult parse(const std::wstring &expression, VariableScope *scope = nullptr)
{
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = scope};

	return ParseExpression(expression, registry, context);
}

static float value_of(const std::wstring &expression)
{
	const ExpressionParseResult result = parse(expression);

	EXPECT_TRUE(result.node != nullptr);
	return result.node->evaluate(nullptr);
}

static bool same_bits(const float a, const float b)
{
	return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b);
}

static void test_precedence_and_associativity()
{
	struct Case {
		const wchar_t *expression;
		float expected;
	};

	const Case cases[] = {
		{.expression = L"1 + 2 * 3", .expected = 7},
		{.expression = L"(1 + 2) * 3", .expected = 9},
		{.expression = L"2 * (3 + 4)", .expected = 14},
		{.expression = L"((1))", .expected = 1},
		// Left-associative binary operators:
		{.expression = L"10 - 4 - 3", .expected = 3},
		{.expression = L"100 / 10 / 5", .expected = 2},
		{.expression = L"5 > 3 > 1", .expected = 0},
		// The exponent is right-associative:
		{.expression = L"2 ** 3 ** 2", .expected = 512},
		// Unary operators bind tighter than the exponent, so 4**-1 works:
		{.expression = L"4 ** -1", .expected = 0.25f},
		{.expression = L"-2 ** 2", .expected = 4},
		{.expression = L"2 * -3", .expected = -6},
		{.expression = L"- - 3", .expected = 3},
		{.expression = L"!0 + 1", .expected = 2},
		{.expression = L"~0", .expected = -1},
		{.expression = L"7 % 4", .expected = 3},
		{.expression = L"7 // 2", .expected = 3},
		// Additive binds tighter than shift, shift tighter than relational:
		{.expression = L"1 + 2 << 1", .expected = 6},
		{.expression = L"1 << 2 < 5", .expected = 1},
		{.expression = L"1 < 2 == 1", .expected = 1},
		{.expression = L"6 & 3", .expected = 2},
		{.expression = L"6 | 1", .expected = 7},
		{.expression = L"6 ^ 3", .expected = 5},
		// Bitwise and binds tighter than xor, xor than or:
		{.expression = L"1 | 6 ^ 3 & 2", .expected = 5},
		// Logical and binds tighter than or:
		{.expression = L"1 || 0 && 0", .expected = 1},
		{.expression = L"(1 || 0) && 0", .expected = 0},
		{.expression = L"3 == 3.0", .expected = 1},
		{.expression = L"3 != 3", .expected = 0},
	};

	for (const auto &[expression, expected] : cases) {
		const float actual = value_of(expression);
		if (!(actual == expected))
			std::fprintf(stderr, "expression %ls gave %f, expected %f\n", expression, actual, expected);
		EXPECT_TRUE(actual == expected);
	}
}

static void test_functions()
{
	EXPECT_TRUE(value_of(L"abs(-3)") == 3.0f);
	EXPECT_TRUE(value_of(L"floor(2.7)") == 2.0f);
	EXPECT_TRUE(value_of(L"ceil(2.1)") == 3.0f);
	EXPECT_TRUE(value_of(L"round(2.5)") == 3.0f);
	EXPECT_TRUE(value_of(L"sign(-5)") == -1.0f);
	EXPECT_TRUE(value_of(L"saturate(2)") == 1.0f);
	EXPECT_TRUE(value_of(L"sqrt(16)") == 4.0f);
	EXPECT_TRUE(value_of(L"frac(2.25)") == 0.25f);
	EXPECT_TRUE(value_of(L"countbits(7)") == 3.0f);
	EXPECT_TRUE(value_of(L"abs(1 - 4) * 2") == 6.0f);
	EXPECT_TRUE(value_of(L"random(0)") == 0.0f);
}

static void test_division_and_comparison_edges()
{
	EXPECT_TRUE(std::isinf(value_of(L"1 / 0")) && value_of(L"1 / 0") > 0);
	EXPECT_TRUE(std::isinf(value_of(L"-1 / 0")) && value_of(L"-1 / 0") < 0);
	EXPECT_TRUE(std::isnan(value_of(L"0 / 0")));
	EXPECT_TRUE(std::isinf(value_of(L"1 // 0")));
	EXPECT_TRUE(std::isnan(value_of(L"5 % 0")));
	EXPECT_TRUE(value_of(L"1 / 0 > 5") == 1.0f);

	// NaN compares unequal to itself, even through the same expression:
	EXPECT_TRUE(value_of(L"0 / 0 == 0 / 0") == 0.0f);
	EXPECT_TRUE(value_of(L"0 / 0 != 0 / 0") == 1.0f);

	// The triple forms compare bit patterns, which tells -0 from +0:
	EXPECT_TRUE(value_of(L"0 == -0") == 1.0f);
	EXPECT_TRUE(value_of(L"0 === -0") == 0.0f);
	EXPECT_TRUE(value_of(L"0 !== -0") == 1.0f);
	EXPECT_TRUE(value_of(L"1 === 1") == 1.0f);
	EXPECT_TRUE(same_bits(value_of(L"-0"), -0.0f));
}

static void test_integer_conversion_edges()
{
	// Values that fit are truncated towards zero:
	EXPECT_TRUE(value_of(L"7.9 & 6") == 6.0f);
	EXPECT_TRUE(value_of(L"-1.5 & 255") == 255.0f);
	EXPECT_TRUE(value_of(L"-8 >> 1") == -4.0f);
	EXPECT_TRUE(value_of(L"1 << 31") == -2147483648.0f);

	// Values that do not fit saturate:
	EXPECT_TRUE(value_of(L"5000000000 & 1") == 1.0f);
	EXPECT_TRUE(value_of(L"-5000000000 & 1") == 0.0f);
	EXPECT_TRUE(value_of(L"1 / 0 & 255") == 255.0f);
	EXPECT_TRUE(value_of(L"~5000000000") == -2147483648.0f);

	EXPECT_TRUE(value_of(L"(0 / 0) | 0") == 0.0f);
	EXPECT_TRUE(value_of(L"countbits(0 / 0)") == 0.0f);

	// countbits covers the signed and the unsigned range:
	EXPECT_TRUE(value_of(L"countbits(-1)") == 32.0f);
	EXPECT_TRUE(value_of(L"countbits(2147483648)") == 1.0f);
	EXPECT_TRUE(value_of(L"countbits(5000000000)") == 32.0f);

	// Only the low five bits of a shift count are used:
	EXPECT_TRUE(value_of(L"1 << 40") == 256.0f);
	EXPECT_TRUE(value_of(L"256 >> 40") == 1.0f);
	EXPECT_TRUE(value_of(L"1 << -1") == -2147483648.0f);
}

static void test_operands_and_context()
{
	state.timing.gTime = 5;
	state.timing.frame_no = 7;
	state.runtime.mResolutionInfo.width = 1920;
	state.runtime.mResolutionInfo.height = 1080;

	EXPECT_TRUE(value_of(L"time + frame_number") == 12.0f);
	EXPECT_TRUE(value_of(L"res_width / res_height * 9") > 15.9f);
	EXPECT_TRUE(value_of(L"sli + stereo_active + stereo_available") == 0.0f);

	// Operands that need a command list are not readable outside of one:
	const ExpressionParseResult outside = parse(L"fps");
	EXPECT_TRUE(outside.node == nullptr);
	EXPECT_TRUE(outside.error == L"Unrecognised identifier: fps");

	VariableScope scope;
	scope.emplace_front();
	EXPECT_TRUE(parse(L"fps + frame_time", &scope).node != nullptr);

	ScriptVariable variable(L"$a", 3.0f, VariableFlags::NONE);
	scope.front()[L"$a"] = &variable;
	const ExpressionParseResult read = parse(L"$a * 2", &scope);
	EXPECT_TRUE(read.node != nullptr);
	EXPECT_TRUE(read.node->evaluate(nullptr) == 6.0f);

	variable.fval = 4.0f;
	EXPECT_TRUE(read.node->evaluate(nullptr) == 8.0f);
}

static std::shared_ptr<OperandNode> make_kind_constant(const uint32_t kind)
{
	return std::make_shared<ConstantNode>(static_cast<float>(kind));
}

static void test_duplicate_keywords()
{
	OperandRegistry duplicated;
	duplicated.add_keyword(L"dup", make_kind_constant, 1);
	duplicated.add_keyword(L"DUP", make_kind_constant, 2);

	EXPECT_EQ(duplicated.duplicate_keywords().size(), static_cast<size_t>(1));

	// The first registration is the one kept:
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = nullptr};
	const ExpressionParseResult result = ParseExpression(L"dup", duplicated, context);
	EXPECT_TRUE(result.node != nullptr);
	EXPECT_TRUE(result.node->evaluate(nullptr) == 1.0f);
}

static std::shared_ptr<OperandNode> resolve_resource_target(const std::wstring &token, const OperandLookupScope &)
{
	if (token.compare(0, 9, L"resource\\"))
		return nullptr;

	return std::make_shared<ConstantNode>(9.0f);
}

// A keyword matches only a whole token: a token that is a prefix of a keyword,
// or that the keyword is a prefix of, is not that keyword.
static void test_keyword_whole_token()
{
	state.timing.gTime = 5;
	state.timing.gFrameTime = 9;

	EXPECT_TRUE(value_of(L"time") == 5.0f);
	EXPECT_TRUE(value_of(L"frame_time") == 9.0f);
	EXPECT_TRUE(parse(L"tim").node == nullptr);
	EXPECT_TRUE(parse(L"timer").node == nullptr);
	EXPECT_TRUE(parse(L"frame_").node == nullptr);

	// Keywords that are prefixes of each other keep their own value:
	OperandRegistry nested;
	RegisterCoreOperands(nested);
	nested.add_keyword(L"resource_filter", make_kind_constant, 7);
	nested.add_keyword(L"resource_filter_x", make_kind_constant, 8);
	nested.add_resolver(OperandStage::Target, resolve_resource_target);

	VariableScope scope;
	scope.emplace_front();
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = &scope};
	const auto evaluate = [&](const wchar_t *expression) {
		const ExpressionParseResult result = ParseExpression(expression, nested, context);

		EXPECT_TRUE(result.node != nullptr);
		return result.node->evaluate(nullptr);
	};

	EXPECT_TRUE(evaluate(L"resource_filter") == 7.0f);
	EXPECT_TRUE(evaluate(L"resource_filter_x") == 8.0f);
	EXPECT_TRUE(evaluate(L"time") == 5.0f);
	EXPECT_TRUE(evaluate(L"frame_time") == 9.0f);

	// `resource` is a prefix of the `resource_filter` keyword, but starts a custom resource:
	EXPECT_TRUE(evaluate(L"resource\\ns\\name") == 9.0f);
	EXPECT_TRUE(evaluate(L"resource\\ns\\name / 3") == 3.0f);
	EXPECT_TRUE(evaluate(L"resource\\character\\gamepalette->size / 3") == 3.0f);
}

static void test_optimise_folding()
{
	state.hunting.hunting = HUNTING_MODE_DISABLED;

	// Constants fold, and so do the Core operands that are constant while hunting is off:
	ExpressionNodePtr folded = parse(L"1 + 2 * 3").node;
	EXPECT_TRUE(optimise_expression(folded));
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(folded.get()) != nullptr);
	EXPECT_TRUE(folded->evaluate(nullptr) == 7.0f);

	folded = parse(L"hunting + frame_analysis + sli + 2", nullptr).node;
	EXPECT_TRUE(folded == nullptr);

	VariableScope scope;
	scope.emplace_front();
	folded = parse(L"hunting + frame_analysis + sli + stereo_active + 2", &scope).node;
	EXPECT_TRUE(optimise_expression(folded));
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(folded.get()) != nullptr);
	EXPECT_TRUE(folded->evaluate(nullptr) == 2.0f);

	// Once hunting is on they read at run time and stay put:
	state.hunting.hunting = 1;
	ExpressionNodePtr live = parse(L"hunting + 2").node;
	optimise_expression(live);
	EXPECT_TRUE(dynamic_cast<OperatorNode *>(live.get()) != nullptr);
	EXPECT_TRUE(live->evaluate(nullptr) == 3.0f);
	state.hunting.hunting = HUNTING_MODE_DISABLED;

	// Run-time operands are not folded, but the constants around them are:
	ScriptVariable variable(L"$a", 3.0f, VariableFlags::NONE);
	scope.front()[L"$a"] = &variable;
	ExpressionNodePtr partial = parse(L"$a + 1 * 2", &scope).node;
	EXPECT_TRUE(optimise_expression(partial));

	const auto *const op = dynamic_cast<OperatorNode *>(partial.get());
	EXPECT_TRUE(op != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(op->rhs.get()) != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(op->lhs.get()) == nullptr);
	EXPECT_TRUE(partial->evaluate(nullptr) == 5.0f);

	variable.fval = 10.0f;
	EXPECT_TRUE(partial->evaluate(nullptr) == 12.0f);

	// Time and variables only fold when the caller asks for it:
	ExpressionNodePtr timed = parse(L"time * 2").node;
	float result = 0;
	EXPECT_FALSE(timed->static_evaluate(&result, false));
	EXPECT_TRUE(timed->static_evaluate(&result, true));
	EXPECT_TRUE(result == 10.0f);
	EXPECT_FALSE(optimise_expression(timed));
}

static void test_random_is_not_folded()
{
	ExpressionNodePtr random = parse(L"random(500 * 2) + 2 * 3").node;
	optimise_expression(random);

	const auto *const sum = dynamic_cast<OperatorNode *>(random.get());
	EXPECT_TRUE(sum != nullptr);
	EXPECT_TRUE(random->evaluate(nullptr) != random->evaluate(nullptr));

	// The constants in and around it still fold:
	const auto *const call = dynamic_cast<OperatorNode *>(sum->lhs.get());
	EXPECT_TRUE(call != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(call->rhs.get()) != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(sum->rhs.get()) != nullptr);

	// A setting reads its value once, so it can still use one:
	float value = -1;
	EXPECT_FALSE(random->constant_value(&value));
	EXPECT_TRUE(random->static_evaluate(&value, false));
	EXPECT_TRUE(value >= 6.0f && value < 1006.0f);
}

static void expect_error(const std::wstring &expression, const std::wstring &message, const size_t pos)
{
	const ExpressionParseResult result = parse(expression);

	if (result.node || result.error != message || result.error_pos != pos)
		std::fprintf(stderr, "expression %ls: got \"%ls\" at %zu\n", expression.c_str(), result.error.c_str(), result.error_pos);

	EXPECT_TRUE(result.node == nullptr);
	EXPECT_TRUE(result.error == message);
	EXPECT_EQ(result.error_pos, pos);
}

static void test_errors()
{
	expect_error(L"nosuchoperand", L"Unrecognised identifier: nosuchoperand", 0);
	expect_error(L"1 + nosuchoperand", L"Unrecognised identifier: nosuchoperand", 4);
	expect_error(L"$nosuchvariable", L"Variable not recognized: $nosuchvariable", 0);
	expect_error(L"$poolfoo[$a]", L"Variable not recognized: $poolfoo[$a]", 0);
	expect_error(L"$poolfoo[$a:$b]", POOL_VARIABLE_RANGE_ERROR + std::wstring(L"$poolfoo[$a:$b]"), 0);
	expect_error(L"1 + $poolfoo[0:3] * 2", POOL_VARIABLE_RANGE_ERROR + std::wstring(L"$poolfoo[0:3]"), 4);
	expect_error(L"1 + poolfoo[*]->position", POOL_RANGE_READ_ERROR + std::wstring(L"poolfoo[*]->position"), 4);
	expect_error(L"poolfoo[$a:$b]->volume * 2", POOL_RANGE_READ_ERROR + std::wstring(L"poolfoo[$a:$b]->volume"), 0);
	expect_error(L"poolfoo[$a]->volume", L"Unrecognised identifier: poolfoo[$a]->volume", 0);
	expect_error(L"", L"Empty expression", 0);
	expect_error(L"()", L"Empty expression", 0);
	expect_error(L"1 +", L"Unexpected", 2);
	expect_error(L"1 2", L"Unexpected identifier", 2);
	expect_error(L"(1", L"Unmatched (", 0);
	expect_error(L"1)", L"Unmatched )", 1);
	expect_error(L"-()", L"Expression inside parentheses must not be empty", 0);
}

// The index of `nest[...]` is parsed through the registry, like the index of a pool target.
static const OperandRegistry *nesting_registry = nullptr;

static std::shared_ptr<OperandNode> resolve_nested_index(const std::wstring &token, const OperandLookupScope &context)
{
	if (!token.starts_with(L"nest[") || !token.ends_with(L"]"))
		return nullptr;

	if (!ParseExpression(token.substr(5, token.size() - 6), *nesting_registry, context).node)
		return nullptr;

	return std::make_shared<ConstantNode>(1.0f);
}

static std::wstring nest_to_depth(const size_t depth)
{
	std::wstring text;

	for (size_t i = 0; i < depth; i++)
		text += L"nest[";

	text += L"1";
	text.append(depth, L']');

	return text;
}

// Each level carries its own run of unary operators before the nested operand.
static std::wstring nest_with_unary(const size_t depth, const size_t unary_per_level)
{
	std::wstring text;

	for (size_t i = 0; i < depth; i++)
		text += std::wstring(unary_per_level, L'!') + L"nest[";

	text += L"1";
	text.append(depth, L']');

	return text;
}

// ParseCompoundExpression opens the shared token budget like ParseExpression:
// the count must not carry over between lines, and nested operands must not reset it.
static void test_compound_token_budget()
{
	const std::wstring too_many = L"Expression has too many tokens";

	OperandRegistry nesting;
	nesting.add_resolver(OperandStage::Target, resolve_nested_index);
	nesting_registry = &nesting;
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = nullptr};

	for (size_t i = 0; i < 300; i++)
		EXPECT_TRUE(ParseCompoundExpression(L"0", L"+", L"1", registry, context).node != nullptr);

	std::wstring rhs = L"nest[1]";
	for (size_t i = 0; i < 1000; i++)
		rhs += L"+nest[1]";

	const ExpressionParseResult refused = ParseCompoundExpression(L"0", L"+", rhs, nesting, context);
	EXPECT_TRUE(refused.node == nullptr);
	EXPECT_TRUE(refused.error == too_many);

	EXPECT_TRUE(ParseCompoundExpression(L"0", L"+", L"1", registry, context).node != nullptr);
}

static void test_nesting_limits()
{
	const size_t excessive = 100000;
	const std::wstring too_many = L"Expression has too many tokens";

	const ExpressionParseResult parens = parse(std::wstring(excessive, L'(') + L"1" + std::wstring(excessive, L')'));
	EXPECT_TRUE(parens.node == nullptr);
	EXPECT_TRUE(parens.error == too_many);

	std::wstring chain = L"1";
	for (size_t i = 0; i < excessive; i++)
		chain += L"+1";
	EXPECT_TRUE(parse(chain).error == too_many);

	EXPECT_TRUE(parse(std::wstring(excessive, L'-') + L"1").error == too_many);

	OperandRegistry nesting;
	nesting.add_resolver(OperandStage::Target, resolve_nested_index);
	nesting_registry = &nesting;
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = nullptr};

	EXPECT_TRUE(ParseExpression(nest_to_depth(8), nesting, context).node != nullptr);
	EXPECT_TRUE(ParseExpression(nest_to_depth(200), nesting, context).node == nullptr);

	// The token budget covers the whole outermost parse, so nested levels cannot multiply it:
	// each level fits the budget alone, but three together build a tree of about 900 nodes.
	const size_t unary_per_level = 300;
	EXPECT_TRUE(ParseExpression(nest_with_unary(1, unary_per_level), nesting, context).node != nullptr);
	EXPECT_TRUE(ParseExpression(nest_with_unary(3, unary_per_level), nesting, context).node == nullptr);
	EXPECT_TRUE(ParseExpression(nest_with_unary(1, unary_per_level), nesting, context).node != nullptr);
}

static void test_pool_index_range_detection()
{
	EXPECT_TRUE(HasPoolIndexRange(L"$A[0:1]"));
	EXPECT_TRUE(HasPoolIndexRange(L"$A[$B[0]:2]"));
	EXPECT_TRUE(HasPoolIndexRange(L"$A[(1+2):$n]"));

	EXPECT_FALSE(HasPoolIndexRange(L"$A[0]"));
	EXPECT_FALSE(HasPoolIndexRange(L"$A[$B[0:1]]"));
	EXPECT_FALSE(HasPoolIndexRange(L"$A[(0:1)]"));
	EXPECT_FALSE(HasPoolIndexRange(L"$A"));
	EXPECT_FALSE(HasPoolIndexRange(L"$A[0:1"));
}

static void test_reads_of_a_pool_index_range()
{
	EXPECT_TRUE(ReadsPoolIndexRange(L"poolfoo[*]->volume"));
	EXPECT_TRUE(ReadsPoolIndexRange(L"poolfoo[$a:$b + 1]->volume"));
	EXPECT_TRUE(ReadsPoolIndexRange(L"pool\\mod\\foo[poolbar[0]:2]->length"));

	EXPECT_FALSE(ReadsPoolIndexRange(L"poolfoo[$a]->volume"));
	EXPECT_FALSE(ReadsPoolIndexRange(L"poolfoo[poolbar[*]->volume]->volume"));
	EXPECT_FALSE(ReadsPoolIndexRange(L"poolfoo[*]"));
	EXPECT_FALSE(ReadsPoolIndexRange(L"resourcefoo[0:1]->size"));
}

int main()
{
	RegisterCoreOperands(registry);

	test_precedence_and_associativity();
	test_functions();
	test_division_and_comparison_edges();
	test_integer_conversion_edges();
	test_operands_and_context();
	test_duplicate_keywords();
	test_keyword_whole_token();
	test_optimise_folding();
	test_random_is_not_folded();
	test_errors();
	test_compound_token_budget();
	test_nesting_limits();
	test_pool_index_range_detection();
	test_reads_of_a_pool_index_range();

	// A registry nobody registered in knows no operands at all:
	const OperandRegistry empty;
	const OperandLookupScope context{.ini_namespace = &state.config.gDefaultNamespace, .scope = nullptr};
	EXPECT_TRUE(ParseExpression(L"time", empty, context).node == nullptr);

	return 0;
}
