// Compound assignment ("$x += 1"): the line split, the "target op (rhs)" expression,
// its parse errors, and how the assignment commands treat the result.
#include "../../Core/Commands/AssignmentCommands.h"
#include "../../Core/Expressions/Operators.h"
#include "../../Core/Runtime/RuntimeBackend.h"
#include "../../Core/State/CoreState.h"
#include "../../Script/Expressions/CompoundAssignment.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "tests/test_support.h"

#include <bit>
#include <cstdint>
#include <string>

using namespace xxmi;

namespace {

// Stands in for the backend ini param operand, which reads slot 0 ("x").
class IniParamOperand final : public OperandNode {
public:
	float evaluate(ExecutionContext *) override { return *IniParamSlot(0); }
};

std::shared_ptr<OperandNode> resolve_ini_param(const std::wstring &token, const OperandContext &)
{
	if (token != L"x")
		return nullptr;

	return std::make_shared<IniParamOperand>();
}

class NodeExpression final : public Expression {
public:
	explicit NodeExpression(ExpressionNodePtr node) : node(std::move(node)) {}
	float evaluate(ExecutionContext &context) override { return node->evaluate(&context); }

private:
	ExpressionNodePtr node;
};

class QuietContext final : public ExecutionContext {
public:
	void ScriptLog(const wchar_t *) override {}
};

}

static OperandRegistry registry;
static VariableScope scope;
static ScriptVariable variable(L"$x", 0.0f, VariableFlags::NONE);

static OperandContext context()
{
	return OperandContext{.ini_namespace = &core_state().config.gDefaultNamespace, .scope = &scope};
}

static ExpressionParseResult compound(const std::wstring &target, const std::wstring &op, const std::wstring &rhs)
{
	return ParseCompoundExpression(target, op, rhs, registry, context());
}

static float compound_value(const std::wstring &target, const std::wstring &op, const std::wstring &rhs)
{
	const ExpressionParseResult result = compound(target, op, rhs);

	EXPECT_TRUE(result.node != nullptr);
	return result.node->evaluate(nullptr);
}

static float plain_value(const std::wstring &expression)
{
	const ExpressionParseResult result = ParseExpression(expression, registry, context());

	EXPECT_TRUE(result.node != nullptr);
	return result.node->evaluate(nullptr);
}

static bool same_bits(const float a, const float b)
{
	return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b);
}

static void expect_split(const wchar_t *key, const wchar_t *val, const wchar_t *target, const wchar_t *op, const wchar_t *rhs)
{
	CompoundAssignment parts;
	std::wstring split_rhs;

	EXPECT_TRUE(SplitCompoundAssignment(key, val, parts, split_rhs));
	EXPECT_TRUE(parts.target == target);
	EXPECT_TRUE(parts.op == op);
	EXPECT_TRUE(split_rhs == rhs);
}

static void expect_not_compound(const wchar_t *key, const wchar_t *val)
{
	CompoundAssignment parts;
	std::wstring rhs;

	EXPECT_FALSE(SplitCompoundAssignment(key, val, parts, rhs));
}

static void test_split()
{
	const wchar_t *operators[] = {L"+", L"-", L"*", L"/", L"//", L"%", L"**", L"<<", L">>", L"&", L"|", L"^", L"&&", L"||"};

	for (const wchar_t *op : operators) {
		std::wstring key = std::wstring(L"$x ") + op;

		expect_split(key.c_str(), L"1", L"$x", op, L"1");
	}

	// The space before the operator is not part of the target:
	expect_split(L"x0  *", L"2", L"x0", L"*", L"2");
	expect_split(L"$x+", L"1", L"$x", L"+", L"1");

	// Whitespace inside a pool index stays:
	expect_split(L"$PoolFoo[$i + 1] |", L"4", L"$PoolFoo[$i + 1]", L"|", L"4");

	// Plain assignments and the comparison operators are not compound:
	expect_not_compound(L"$x", L"1");
	expect_not_compound(L"$x ", L"1");
	expect_not_compound(L"$x <", L"1");
	expect_not_compound(L"$x >", L"1");
	expect_not_compound(L"$x !", L"1");
	expect_not_compound(L"$x =", L"1");

	// Nothing to apply the operator to, or nothing to apply:
	expect_not_compound(L"+", L"1");
	expect_not_compound(L" +", L"1");
	expect_not_compound(L"$x +", L"");
}

static void test_single_token()
{
	EXPECT_TRUE(IsSingleToken(L"$x"));
	EXPECT_TRUE(IsSingleToken(L"x0"));
	EXPECT_TRUE(IsSingleToken(L"$PoolFoo[$i + 1]"));

	// "$x ++= 1" and "$x foo += 1" leave junk next to the target:
	EXPECT_FALSE(IsSingleToken(L"$x +"));
	EXPECT_FALSE(IsSingleToken(L"$x foo"));
	EXPECT_FALSE(IsSingleToken(L"$PoolFoo[$i] foo"));
}

// Every operator, on an integer-valued and a fractional target:
// the compound form is the plain expression with the right hand side in parentheses.
static void test_operators()
{
	struct Case {
		const wchar_t *op;
		float expected_int;
	};

	// With $x = 7 and a right hand side of 3:
	const Case int_cases[] = {
		{.op = L"+", .expected_int = 10}, {.op = L"-", .expected_int = 4}, {.op = L"*", .expected_int = 21}, {.op = L"/", .expected_int = 7.0f / 3.0f}, {.op = L"//", .expected_int = 2}, {.op = L"%", .expected_int = 1}, {.op = L"**", .expected_int = 343},
		{.op = L"<<", .expected_int = 56}, {.op = L">>", .expected_int = 0}, {.op = L"&", .expected_int = 3}, {.op = L"|", .expected_int = 7}, {.op = L"^", .expected_int = 4}, {.op = L"&&", .expected_int = 1}, {.op = L"||", .expected_int = 1},
	};

	for (const auto &[op, expected_int] : int_cases) {
		variable.fval = 7;
		const float actual = compound_value(L"$x", op, L"3");

		if (!same_bits(actual, expected_int))
			std::fprintf(stderr, "7 %ls= 3 gave %f, expected %f\n", op, actual, expected_int);
		EXPECT_TRUE(same_bits(actual, expected_int));
		EXPECT_TRUE(same_bits(actual, plain_value(std::wstring(L"$x ") + op + L" (3)")));
	}

	const wchar_t *operators[] = {L"+", L"-", L"*", L"/", L"//", L"%", L"**", L"<<", L">>", L"&", L"|", L"^", L"&&", L"||"};

	for (const wchar_t *op : operators) {
		variable.fval = 7.5f;
		const float actual = compound_value(L"$x", op, L"2.25");
		const float plain = plain_value(std::wstring(L"$x ") + op + L" (2.25)");

		if (!same_bits(actual, plain))
			std::fprintf(stderr, "7.5 %ls= 2.25 gave %f, plain %f\n", op, actual, plain);
		EXPECT_TRUE(same_bits(actual, plain));
	}

	variable.fval = 7.5f;
	EXPECT_TRUE(compound_value(L"$x", L"+", L"2.25") == 9.75f);
	EXPECT_TRUE(compound_value(L"$x", L"*", L"2") == 15.0f);
	EXPECT_TRUE(compound_value(L"$x", L"%", L"2") == 1.5f);
}

// The right hand side is evaluated whole, whatever its operators bind to:
static void test_right_hand_side_is_a_tree()
{
	variable.fval = 10;

	EXPECT_TRUE(compound_value(L"$x", L"-", L"1 + 1") == 8.0f);
	EXPECT_TRUE(compound_value(L"$x", L"*", L"2 + 3") == 50.0f);
	EXPECT_TRUE(compound_value(L"$x", L"/", L"1 + 1") == 5.0f);
	EXPECT_TRUE(compound_value(L"$x", L"-", L"(1 + 1) * 2") == 6.0f);
	EXPECT_TRUE(compound_value(L"$x", L"-", L"-1") == 11.0f);
	EXPECT_TRUE(compound_value(L"$x", L"**", L"2 ** 3") == 1e8f);
	EXPECT_TRUE(compound_value(L"$x", L"&&", L"0 || 1") == 1.0f);
	EXPECT_TRUE(compound_value(L"$x", L"<<", L"1 + 1") == 40.0f);
}

static void expect_error(const ExpressionParseResult &result, const std::wstring &message, const size_t pos, const bool in_target)
{
	if (result.node || result.error != message || result.error_pos != pos || result.error_in_target != in_target)
		std::fprintf(stderr, "got \"%ls\" at %zu (target: %d)\n", result.error.c_str(), result.error_pos, static_cast<int>(result.error_in_target));

	EXPECT_TRUE(result.node == nullptr);
	EXPECT_TRUE(result.error == message);
	EXPECT_EQ(result.error_pos, pos);
	EXPECT_EQ(result.error_in_target, in_target);
}

static void test_errors()
{
	// A parenthesis cannot pair across the two sides:
	expect_error(compound(L"$x", L"-", L"1) + (2"), L"Unmatched )", 1, false);
	expect_error(compound(L"$x", L"-", L"(1"), L"Unmatched (", 0, false);

	expect_error(compound(L"$x", L"+", L"$nosuchvariable"), L"Variable not recognized: $nosuchvariable", 0, false);
	expect_error(compound(L"$x", L"+", L"1 +"), L"Unexpected", 2, false);
	expect_error(compound(L"$x", L"+", L"1 2"), L"Unexpected identifier", 2, false);
	expect_error(compound(L"$x", L"+", L"  "), L"Expression inside parentheses must not be empty", 0, false);

	// Only an error in the target text is reported against the target:
	expect_error(compound(L"$nosuchvariable", L"+", L"1"), L"Variable not recognized: $nosuchvariable", 0, true);
	expect_error(compound(L"$x $x", L"+", L"1"), L"Unexpected identifier", 3, true);
}

static void test_persist_dirty_flag()
{
	QuietContext quiet;
	ScriptVariable persistent(L"$x", 1.0f, VariableFlags::PERSIST);
	scope.front()[L"$x"] = &persistent;

	VariableAssignment assign;
	assign.var = &persistent;
	assign.expression = std::make_unique<NodeExpression>(compound(L"$x", L"+", L"2").node);
	core_state().config.user_config_dirty = false;
	assign.run(quiet);
	EXPECT_TRUE(persistent.fval == 3.0f);
	EXPECT_TRUE(core_state().config.user_config_dirty);

	// A compound that leaves the value alone does not dirty the config:
	assign.expression = std::make_unique<NodeExpression>(compound(L"$x", L"+", L"0").node);
	core_state().config.user_config_dirty = false;
	assign.run(quiet);
	EXPECT_TRUE(persistent.fval == 3.0f);
	EXPECT_FALSE(core_state().config.user_config_dirty);

	// The right hand side reads the value from before the assignment:
	assign.expression = std::make_unique<NodeExpression>(compound(L"$x", L"*", L"$x").node);
	assign.run(quiet);
	EXPECT_TRUE(persistent.fval == 9.0f);

	// Only a persistent variable marks it:
	ScriptVariable plain(L"$x", 1.0f, VariableFlags::NONE);
	scope.front()[L"$x"] = &plain;
	assign.var = &plain;
	assign.expression = std::make_unique<NodeExpression>(compound(L"$x", L"+", L"2").node);
	core_state().config.user_config_dirty = false;
	assign.run(quiet);
	EXPECT_TRUE(plain.fval == 3.0f);
	EXPECT_FALSE(core_state().config.user_config_dirty);

	scope.front()[L"$x"] = &variable;
}

static void test_ini_param_override()
{
	QuietContext quiet;
	float *param = IniParamSlot(0);
	*param = 4.0f;

	ParamOverride override_cmd;
	override_cmd.slot = 0;
	override_cmd.expression = std::make_unique<NodeExpression>(compound(L"x", L"*", L"2 + 1").node);
	override_cmd.run(quiet);
	EXPECT_TRUE(*param == 12.0f);
	EXPECT_TRUE(quiet.update_params);

	// A compound that leaves the value alone does not request an upload:
	QuietContext unchanged;
	override_cmd.expression = std::make_unique<NodeExpression>(compound(L"x", L"-", L"0").node);
	override_cmd.run(unchanged);
	EXPECT_TRUE(*param == 12.0f);
	EXPECT_FALSE(unchanged.update_params);
}

int main()
{
	RegisterCoreOperands(registry);
	registry.add_resolver(OperandStage::IniParam, resolve_ini_param);

	scope.emplace_front();
	scope.front()[L"$x"] = &variable;

	test_split();
	test_single_token();
	test_operators();
	test_right_hand_side_is_a_tree();
	test_errors();
	test_persist_dirty_flag();
	test_ini_param_override();

	return 0;
}
