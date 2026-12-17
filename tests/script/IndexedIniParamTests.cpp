// Indexed ini params ("param[i]", "x[row]", "param[a:b]"): the text scanners,
// the parsed target, its bounds, and reads and assignments through the commands.
#include "../../Core/Commands/AssignmentCommands.h"
#include "../../Core/Commands/IndexedParamOverride.h"
#include "../../Core/Expressions/Operators.h"
#include "../../Core/Runtime/RuntimeBackend.h"
#include "../../Core/State/CoreState.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "../../Script/Expressions/IndexedIniParamParser.h"
#include "../../Script/Expressions/IndexedIniParamText.h"
#include "../../Script/Ini/TimingPrefix.h"
#include "../support/RuntimeBackendStubs.h"
#include "tests/test_support.h"

#include <cmath>
#include <limits>
#include <string>

using namespace xxmi;

namespace {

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
static ScriptVariable variable(L"$i", 0.0f, VariableFlags::NONE);

static OperandContext context()
{
	return OperandContext{.ini_namespace = &core_state().config.gDefaultNamespace, .scope = &scope};
}

static ExpressionNodePtr parse_node(const std::wstring &text)
{
	return ParseExpression(text, registry, context()).node;
}

static float *param(const size_t slot)
{
	return IniParamSlot(slot);
}

static void reset()
{
	test::ResetOverrideStubs();
	core_state().config.iniParamsReserved = 0;
	variable.fval = 0;

	for (size_t i = 0; i < 64; ++i)
		*param(i) = static_cast<float>(i);
}

static bool parse_key(const std::wstring &key, IndexedIniParam &target, std::wstring &error)
{
	const size_t open = IndexedIniParamPrefixLength(key);

	EXPECT_TRUE(open != 0);
	return ParseIndexedIniParamKey(key, open, parse_node, target, &error);
}

static std::wstring key_error(const std::wstring &key)
{
	IndexedIniParam target;
	std::wstring error;

	EXPECT_FALSE(parse_key(key, target, error));
	return error;
}

static float read(const std::wstring &expression, QuietContext &quiet)
{
	const ExpressionNodePtr node = parse_node(expression);

	EXPECT_TRUE(node != nullptr);
	return node->evaluate(&quiet);
}

// The line as the INI reader sees it: "[section] key = value".
static std::unique_ptr<IndexedParamOverride> assignment(const std::wstring &key, const std::wstring &rhs,
		const std::wstring &op = L"")
{
	auto command = std::make_unique<IndexedParamOverride>();
	std::wstring error;
	ExpressionNodePtr node;

	EXPECT_TRUE(parse_key(key, command->target, error));

	if (op.empty()) {
		node = parse_node(rhs);
	} else {
		node = ParseCompoundExpression(L"0", op, rhs, registry, context()).node;
		command->compound_operator = TakeOperator(node);
		EXPECT_TRUE(command->compound_operator != nullptr);
	}

	EXPECT_TRUE(node != nullptr);
	command->expression = std::make_unique<NodeExpression>(node);
	command->format_value = [](float) { return std::wstring(); };
	return command;
}

static void test_prefix_length()
{
	EXPECT_EQ(IndexedIniParamPrefixLength(L"param[1]"), 5u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"PARAM[1]"), 5u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"x[1]"), 1u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"W[1]"), 1u);

	EXPECT_EQ(IndexedIniParamPrefixLength(L"x1"), 0u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"q[1]"), 0u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"params[1]"), 0u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"x"), 0u);
	EXPECT_EQ(IndexedIniParamPrefixLength(L"$x[1]"), 0u);
}

static void test_scan()
{
	size_t separator;

	EXPECT_EQ(ScanIndexedIniParam(L"param[1]", 5, &separator), 8u);
	EXPECT_EQ(separator, std::wstring_view::npos);

	EXPECT_EQ(ScanIndexedIniParam(L"param[1:3]", 5, &separator), 10u);
	EXPECT_EQ(separator, 7u);

	// A nested index or call keeps its own separator:
	EXPECT_EQ(ScanIndexedIniParam(L"x[param[1:2]]", 1, &separator), 13u);
	EXPECT_EQ(separator, std::wstring_view::npos);
	EXPECT_EQ(ScanIndexedIniParam(L"x[(1 : 2)]", 1, &separator), 10u);
	EXPECT_EQ(separator, std::wstring_view::npos);

	// A namespace may hold brackets and colons:
	EXPECT_EQ(ScanIndexedIniParam(L"x[$\\a[b:c\\v]", 1, &separator), 12u);
	EXPECT_EQ(separator, std::wstring_view::npos);

	EXPECT_EQ(ScanIndexedIniParam(L"param[1", 5, &separator), 0u);
	EXPECT_EQ(ScanIndexedIniParam(L"param[(1]", 5, &separator), 9u);
}

static void test_assignment_delimiter()
{
	std::wstring line = L"param[$i == 1] = 2";
	EXPECT_EQ(FindIndexedIniParamAssignmentDelimiter(line, line.find(L'=')), line.find(L'=', 14));

	line = L"post x[$i >= 1] = 2";
	EXPECT_EQ(FindIndexedIniParamAssignmentDelimiter(line, line.find(L'=')), line.find(L'=', 16));

	// Nothing to skip when the first = already follows the target:
	line = L"param[1] = 2";
	EXPECT_EQ(FindIndexedIniParamAssignmentDelimiter(line, line.find(L'=')), 9u);
	line = L"$x = param[$i == 1]";
	EXPECT_EQ(FindIndexedIniParamAssignmentDelimiter(line, line.find(L'=')), 3u);
}

static void test_timing_prefix()
{
	bool post = false;

	EXPECT_EQ(TimingPrefixLength(L"post x = 1", &post), 5u);
	EXPECT_TRUE(post);
	EXPECT_EQ(TimingPrefixLength(L"PRE x = 1", &post), 4u);
	EXPECT_FALSE(post);
	EXPECT_EQ(TimingPrefixLength(L"posts x = 1"), 0u);
	EXPECT_EQ(TimingPrefixLength(L"x = 1"), 0u);
}

static void test_parse_targets()
{
	IndexedIniParam target;
	std::wstring error;

	EXPECT_TRUE(parse_key(L"param[5]", target, error));
	EXPECT_EQ(target.first.literal, 5);
	EXPECT_TRUE(target.first.node == nullptr);
	EXPECT_FALSE(target.last.has_value());
	EXPECT_TRUE(target.component == core::IniParamComponent::Type::INVALID);

	IndexedIniParam component;
	EXPECT_TRUE(parse_key(L"Z[ 3 ]", component, error));
	EXPECT_EQ(component.first.literal, 3);
	EXPECT_TRUE(component.component == core::IniParamComponent::Type::Z);

	IndexedIniParam range;
	EXPECT_TRUE(parse_key(L"param[2:6]", range, error));
	EXPECT_EQ(range.first.literal, 2);
	EXPECT_EQ(range.last->literal, 6);

	// A runtime bound keeps its expression:
	IndexedIniParam runtime;
	EXPECT_TRUE(parse_key(L"y[$i + 1]", runtime, error));
	EXPECT_TRUE(runtime.first.node != nullptr);
	EXPECT_EQ(runtime.first.literal, -1);
}

static void test_parse_errors()
{
	EXPECT_TRUE(key_error(L"param[1") == L"Unterminated IniParam index");
	EXPECT_TRUE(key_error(L"param[1]x") == L"Unexpected text after the IniParam index");
	EXPECT_TRUE(key_error(L"param[]") == L"Empty IniParam index");
	EXPECT_TRUE(key_error(L"param[1:]") == L"Empty IniParam index");
	EXPECT_TRUE(key_error(L"param[1 +]") == L"Invalid IniParam index expression");
	EXPECT_TRUE(key_error(L"param[4:2]") == L"Reversed IniParam range, the first index is greater than the last");

	EXPECT_TRUE(key_error(L"param[-1]") == L"IniParam index -1 is out of range, valid indices are 0 to 65535");
	EXPECT_TRUE(key_error(L"param[65536]") == L"IniParam index 65536 is out of range, valid indices are 0 to 65535");
	EXPECT_TRUE(key_error(L"x[16384]") == L"IniParam index 16384 is out of range, valid indices are 0 to 16383");

	IndexedIniParam last_row;
	IndexedIniParam last_float;
	std::wstring error;
	EXPECT_TRUE(parse_key(L"x[16383]", last_row, error));
	EXPECT_TRUE(parse_key(L"param[65535]", last_float, error));
}

static void test_nested_index_error()
{
	// The inner syntax error is the only hint at what is wrong with the index.
	const ExpressionParseResult result = ParseExpression(L"1 + param[1 +]", registry, context());

	EXPECT_TRUE(result.node == nullptr);
	EXPECT_TRUE(result.error == L"Invalid IniParam index expression: Unexpected");
	EXPECT_EQ(result.error_pos, 4u);
}

static void test_checked_index()
{
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	constexpr float inf = std::numeric_limits<float>::infinity();

	EXPECT_EQ(CheckedIniParamIndex(0.0f, 4), 0);
	EXPECT_EQ(CheckedIniParamIndex(3.9f, 4), 3);
	EXPECT_EQ(CheckedIniParamIndex(4.0f, 4), -1);
	EXPECT_EQ(CheckedIniParamIndex(-0.5f, 4), -1);
	EXPECT_EQ(CheckedIniParamIndex(nan, 4), -1);
	EXPECT_EQ(CheckedIniParamIndex(inf, 4), -1);
	EXPECT_EQ(CheckedIniParamIndex(-inf, 4), -1);
	EXPECT_EQ(CheckedIniParamIndex(1e30f, 4), -1);
}

static void test_reserve()
{
	reset();
	IndexedIniParam target;
	std::wstring error;

	EXPECT_TRUE(parse_key(L"param[9]", target, error));
	target.Reserve();
	EXPECT_EQ(core_state().config.iniParamsReserved, 3);

	EXPECT_TRUE(parse_key(L"x[1:11]", target, error));
	target.Reserve();
	EXPECT_EQ(core_state().config.iniParamsReserved, 12);

	// A runtime bound reserves nothing:
	EXPECT_TRUE(parse_key(L"x[$i]", target, error));
	target.Reserve();
	EXPECT_EQ(core_state().config.iniParamsReserved, 12);
}

static void test_reads()
{
	reset();
	QuietContext quiet;

	// "param[i]" counts floats, "x[row]" counts rows of one component:
	EXPECT_EQ(read(L"param[5]", quiet), 5.0f);
	EXPECT_EQ(read(L"x[2]", quiet), 8.0f);
	EXPECT_EQ(read(L"Y[2]", quiet), 9.0f);
	EXPECT_EQ(read(L"w[0]", quiet), 3.0f);
	EXPECT_EQ(read(L"param[5] + x[1] * 2", quiet), 13.0f);

	// A runtime index, truncated toward zero:
	variable.fval = 2.75f;
	EXPECT_EQ(read(L"param[$i]", quiet), 2.0f);
	EXPECT_EQ(read(L"z[$i]", quiet), 10.0f);
	EXPECT_EQ(read(L"param[param[1] + 1]", quiet), 2.0f);

	EXPECT_EQ(quiet.invalid_ini_param_reads, 0u);
}

static void test_out_of_range_reads()
{
	reset();
	QuietContext quiet;

	variable.fval = 16;
	EXPECT_EQ(read(L"x[$i]", quiet), 0.0f);
	EXPECT_EQ(quiet.invalid_ini_param_reads, 1u);
	EXPECT_EQ(test::OverlayWarnings().size(), 1u);

	// Warned once per target, but every read still counts:
	const ExpressionNodePtr again = parse_node(L"x[$i]");
	EXPECT_EQ(again->evaluate(&quiet), 0.0f);
	EXPECT_EQ(again->evaluate(&quiet), 0.0f);
	EXPECT_EQ(quiet.invalid_ini_param_reads, 3u);
	EXPECT_EQ(test::OverlayWarnings().size(), 2u);

	variable.fval = -1;
	EXPECT_EQ(read(L"param[$i]", quiet), 0.0f);
	EXPECT_EQ(test::OverlayWarnings().size(), 3u);
	EXPECT_TRUE(test::OverlayWarnings()[2].find(L"param[$i]") != std::wstring::npos);
	EXPECT_TRUE(test::OverlayWarnings()[2].find(L"(64 indices available)") != std::wstring::npos);

	// The rows the backend reports bound the index, not the storage:
	reset();
	test::SetIniParamRows(2);
	variable.fval = 2;
	EXPECT_EQ(read(L"x[$i]", quiet), 0.0f);
	variable.fval = 7;
	EXPECT_EQ(read(L"param[$i]", quiet), 7.0f);
	variable.fval = 8;
	EXPECT_EQ(read(L"param[$i]", quiet), 0.0f);
}

static void test_assignments()
{
	reset();
	QuietContext quiet;

	assignment(L"param[5]", L"100")->run(quiet);
	EXPECT_EQ(*param(5), 100.0f);
	EXPECT_TRUE(quiet.update_params);

	assignment(L"y[3]", L"7")->run(quiet);
	EXPECT_EQ(*param(13), 7.0f);

	// A range fills every element with one evaluation:
	assignment(L"param[8:11]", L"-1")->run(quiet);
	for (size_t i = 8; i <= 11; ++i)
		EXPECT_EQ(*param(i), -1.0f);
	EXPECT_EQ(*param(12), 12.0f);

	assignment(L"z[0:2]", L"param[0] + 50")->run(quiet);
	EXPECT_EQ(*param(2), 50.0f);
	EXPECT_EQ(*param(6), 50.0f);
	EXPECT_EQ(*param(10), 50.0f);
	EXPECT_EQ(*param(14), 14.0f);

	// Storing what is already there asks for no upload:
	QuietContext unchanged;
	assignment(L"param[5]", L"100")->run(unchanged);
	EXPECT_FALSE(unchanged.update_params);
}

static void test_compound_assignments()
{
	reset();
	QuietContext quiet;

	assignment(L"x[1]", L"2", L"+")->run(quiet);
	EXPECT_EQ(*param(4), 6.0f);

	// Each element combines with its own value:
	assignment(L"param[8:10]", L"2", L"*")->run(quiet);
	EXPECT_EQ(*param(8), 16.0f);
	EXPECT_EQ(*param(9), 18.0f);
	EXPECT_EQ(*param(10), 20.0f);
	EXPECT_EQ(*param(11), 11.0f);

	// The right hand side is evaluated whole, and once for the range:
	assignment(L"param[0:1]", L"1 + 1", L"-")->run(quiet);
	EXPECT_EQ(*param(0), -2.0f);
	EXPECT_EQ(*param(1), -1.0f);

	assignment(L"param[2]", L"3", L"%")->run(quiet);
	EXPECT_EQ(*param(2), 2.0f);
}

static void test_bounds_skip_writes()
{
	reset();
	QuietContext quiet;

	// An out of range runtime index skips the whole write, and warns once:
	variable.fval = 99;
	const auto out_of_range = assignment(L"param[$i]", L"5");
	out_of_range->run(quiet);
	out_of_range->run(quiet);
	EXPECT_FALSE(quiet.update_params);
	EXPECT_EQ(test::OverlayWarnings().size(), 1u);
	for (size_t i = 0; i < 64; ++i)
		EXPECT_EQ(*param(i), static_cast<float>(i));

	// A range that runs past the end writes nothing, not even its in range part:
	variable.fval = 60;
	assignment(L"param[$i:$i + 10]", L"5")->run(quiet);
	EXPECT_EQ(*param(63), 63.0f);
	EXPECT_EQ(*param(60), 60.0f);

	// A runtime range that comes out reversed:
	variable.fval = 5;
	assignment(L"param[$i:$i - 2]", L"5")->run(quiet);
	EXPECT_EQ(*param(5), 5.0f);
	EXPECT_EQ(test::OverlayWarnings().size(), 3u);
}

static void test_invalid_read_skips_assignment()
{
	reset();
	QuietContext quiet;

	// The failed read is 0, and the assignment that holds it is dropped:
	variable.fval = 99;
	assignment(L"param[1]", L"param[$i] + 5")->run(quiet);
	EXPECT_EQ(*param(1), 1.0f);
	EXPECT_FALSE(quiet.update_params);

	ParamOverride plain;
	plain.slot = 3;
	plain.expression = std::make_unique<NodeExpression>(parse_node(L"param[$i] + 5"));
	plain.run(quiet);
	EXPECT_EQ(*param(3), 3.0f);

	variable.fval = 1;
	plain.run(quiet);
	EXPECT_EQ(*param(3), 6.0f);
}

static void test_expression_errors()
{
	EXPECT_TRUE(ParseExpression(L"param[1:2]", registry, context()).node == nullptr);
	EXPECT_TRUE(ParseExpression(L"param[1:2]", registry, context()).error == L"IniParam ranges require an assignment target");
	EXPECT_TRUE(ParseExpression(L"param[1", registry, context()).error == L"Unterminated IniParam index");
	EXPECT_TRUE(ParseExpression(L"1 + x[99999]", registry, context()).node == nullptr);

	// The error points at the operand:
	EXPECT_EQ(ParseExpression(L"1 + param[1:2]", registry, context()).error_pos, 4u);
}

int main()
{
	RegisterCoreOperands(registry);

	scope.emplace_front();
	scope.front()[L"$i"] = &variable;

	test_prefix_length();
	test_scan();
	test_assignment_delimiter();
	test_timing_prefix();
	test_parse_targets();
	test_parse_errors();
	test_nested_index_error();
	test_checked_index();
	test_reserve();
	test_reads();
	test_out_of_range_reads();
	test_assignments();
	test_compound_assignments();
	test_bounds_skip_writes();
	test_invalid_read_skips_assignment();
	test_expression_errors();

	return 0;
}
