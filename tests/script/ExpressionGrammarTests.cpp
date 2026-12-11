// Expression grammar: precedence, associativity, edge arithmetic,
// constant folding and parse errors, through the same registry the backends fill.
#include "../../Core/Expressions/Operators.h"
#include "../../Core/State/CoreState.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "tests/test_support.h"

#include <cmath>
#include <cstring>
#include <string>

using namespace xxmi;

static CoreState state;

CoreState &core_state()
{
	return state;
}

static OperandRegistry registry;

static ExpressionParseResult parse(const std::wstring &expression, VariableScope *scope = nullptr)
{
	OperandContext context{&state.config.gDefaultNamespace, scope};

	return ParseExpression(expression, registry, context);
}

static float value_of(const std::wstring &expression)
{
	ExpressionParseResult result = parse(expression);

	EXPECT_TRUE(result.node != nullptr);
	return result.node->evaluate(nullptr);
}

static bool same_bits(float a, float b)
{
	return std::memcmp(&a, &b, sizeof(a)) == 0;
}

static void test_precedence_and_associativity()
{
	struct Case {
		const wchar_t *expression;
		float expected;
	};

	const Case cases[] = {
		{L"1 + 2 * 3", 7},
		{L"(1 + 2) * 3", 9},
		{L"2 * (3 + 4)", 14},
		{L"((1))", 1},
		// Left-associative binary operators:
		{L"10 - 4 - 3", 3},
		{L"100 / 10 / 5", 2},
		{L"5 > 3 > 1", 0},
		// The exponent is right-associative:
		{L"2 ** 3 ** 2", 512},
		// Unary operators bind tighter than the exponent, so 4**-1 works:
		{L"4 ** -1", 0.25f},
		{L"-2 ** 2", 4},
		{L"2 * -3", -6},
		{L"- - 3", 3},
		{L"!0 + 1", 2},
		{L"~0", -1},
		{L"7 % 4", 3},
		{L"7 // 2", 3},
		// Additive binds tighter than shift, shift tighter than relational:
		{L"1 + 2 << 1", 6},
		{L"1 << 2 < 5", 1},
		{L"1 < 2 == 1", 1},
		{L"6 & 3", 2},
		{L"6 | 1", 7},
		{L"6 ^ 3", 5},
		// Bitwise and binds tighter than xor, xor than or:
		{L"1 | 6 ^ 3 & 2", 5},
		// Logical and binds tighter than or:
		{L"1 || 0 && 0", 1},
		{L"(1 || 0) && 0", 0},
		{L"3 == 3.0", 1},
		{L"3 != 3", 0},
	};

	for (const Case &c : cases) {
		float actual = value_of(c.expression);
		if (!(actual == c.expected))
			std::fprintf(stderr, "expression %ls gave %f, expected %f\n", c.expression, actual, c.expected);
		EXPECT_TRUE(actual == c.expected);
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
	ExpressionParseResult outside = parse(L"fps");
	EXPECT_TRUE(outside.node == nullptr);
	EXPECT_TRUE(outside.error == L"Unrecognised identifier: fps");

	VariableScope scope;
	scope.emplace_front();
	EXPECT_TRUE(parse(L"fps + frame_time", &scope).node != nullptr);

	ScriptVariable variable(L"$a", 3.0f, VariableFlags::NONE);
	scope.front()[L"$a"] = &variable;
	ExpressionParseResult read = parse(L"$a * 2", &scope);
	EXPECT_TRUE(read.node != nullptr);
	EXPECT_TRUE(read.node->evaluate(nullptr) == 6.0f);

	variable.fval = 4.0f;
	EXPECT_TRUE(read.node->evaluate(nullptr) == 8.0f);
}

static std::shared_ptr<OperandNode> make_kind_constant(uint32_t kind)
{
	return std::make_shared<ConstantNode>((float)kind);
}

static void test_duplicate_keywords()
{
	OperandRegistry duplicated;
	duplicated.add_keyword(L"dup", make_kind_constant, 1, 0);
	duplicated.add_keyword(L"DUP", make_kind_constant, 2, 1);

	EXPECT_EQ(duplicated.duplicate_keywords().size(), (size_t)1);

	// The first registration is the one kept:
	OperandContext context{&state.config.gDefaultNamespace, nullptr};
	ExpressionParseResult result = ParseExpression(L"dup", duplicated, context);
	EXPECT_TRUE(result.node != nullptr);
	EXPECT_TRUE(result.node->evaluate(nullptr) == 1.0f);
}

// Abbreviations resolve as they did when the keywords were one table,
// where the first of the original order wins a shared prefix.
static void test_keyword_prefixes()
{
	state.timing.gTime = 5;
	state.timing.gFrameTime = 9;
	state.timing.frame_no = 7;
	state.analysis.analyse_frame = true;

	EXPECT_TRUE(same_bits(value_of(L"tim"), value_of(L"time")));
	EXPECT_TRUE(same_bits(value_of(L"tim"), 5.0f));

	// frame_time registers first, but frame_analysis came first in the original table:
	VariableScope scope;
	scope.emplace_front();
	ExpressionParseResult shared = parse(L"frame_", &scope);
	EXPECT_TRUE(shared.node != nullptr);
	EXPECT_TRUE(shared.node->evaluate(nullptr) == 1.0f);

	EXPECT_TRUE(parse(L"timer").node == nullptr);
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

	auto *op = dynamic_cast<OperatorNode *>(partial.get());
	EXPECT_TRUE(op != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(op->rhs.get()) != nullptr);
	EXPECT_TRUE(dynamic_cast<ConstantNode *>(op->lhs.get()) == nullptr);
	EXPECT_TRUE(partial->evaluate(nullptr) == 5.0f);

	variable.fval = 10.0f;
	EXPECT_TRUE(partial->evaluate(nullptr) == 12.0f);

	// Time and variables only fold when the caller asks for it:
	ExpressionNodePtr timed = parse(L"time * 2").node;
	float result = 0;
	EXPECT_FALSE(timed->static_evaluate(&result));
	EXPECT_TRUE(timed->static_evaluate(&result, true));
	EXPECT_TRUE(result == 10.0f);
	EXPECT_FALSE(optimise_expression(timed));
}

static void expect_error(const std::wstring &expression, const std::wstring &message, size_t pos)
{
	ExpressionParseResult result = parse(expression);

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
	expect_error(L"", L"Empty expression", 0);
	expect_error(L"()", L"Empty expression", 0);
	expect_error(L"1 +", L"Unexpected", 2);
	expect_error(L"1 2", L"Unexpected identifier", 2);
	expect_error(L"(1", L"Unmatched (", 0);
	expect_error(L"1)", L"Unmatched )", 1);
	expect_error(L"-()", L"Expression inside parentheses must not be empty", 0);
}

int main()
{
	RegisterCoreOperands(registry);

	test_precedence_and_associativity();
	test_functions();
	test_division_and_comparison_edges();
	test_operands_and_context();
	test_keyword_prefixes();
	test_duplicate_keywords();
	test_optimise_folding();
	test_errors();

	// A registry nobody registered in knows no operands at all:
	OperandRegistry empty;
	OperandContext context{&state.config.gDefaultNamespace, nullptr};
	EXPECT_TRUE(ParseExpression(L"time", empty, context).node == nullptr);

	return 0;
}
