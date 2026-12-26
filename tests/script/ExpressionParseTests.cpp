// Expression parsing through the environment's registry: operand names resolve there,
// and a failure warns once with the syntax error, caret and all.
#include "Script/Commands/CommandParsers.h"
#include "Script/Ini/IniIncludes.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

std::unique_ptr<CommandListExpression> Parse(RecordingParseEnvironment &env, const std::wstring &text)
{
	return ParseCommandExpression(env, text, &ini_namespace, nullptr);
}

}

static void TestOperandsResolveThroughTheEnvironmentRegistry()
{
	RecordingParseEnvironment env;

	const std::unique_ptr<CommandListExpression> expression = Parse(env, L"$x * 2 + 1");

	EXPECT_TRUE(expression != nullptr);
	EXPECT_EQ(EvaluateParsed(*expression), 5.0f);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnknownOperandWarnsWithTheCaret()
{
	RecordingParseEnvironment env;

	EXPECT_TRUE(Parse(env, L"$x + $nothing") == nullptr);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
	EXPECT_TRUE(env.warnings[0].message.find(L"Syntax Error: $x + $nothing\n") == 0);
	EXPECT_TRUE(env.warnings[0].message.find(L"^: ") != std::wstring::npos);
	EXPECT_TRUE(env.warnings[0].message.back() == L'\n');
}

static void TestCaretIsIndentedUnderTheErrorPosition()
{
	RecordingParseEnvironment env;

	EXPECT_TRUE(Parse(env, L"1 + ???") == nullptr);
	EXPECT_EQ(env.warnings.size(), 1u);

	const std::wstring &message = env.warnings[0].message;
	const size_t caret = message.find(L'^');
	const size_t line_start = message.find(L'\n') + 1;

	EXPECT_TRUE(caret != std::wstring::npos);
	EXPECT_TRUE(caret - line_start >= 14);
	EXPECT_TRUE(message.find_first_not_of(L' ', line_start) == caret);
}

static void TestUnregisteredOperandsFailWithoutAWarning()
{
	RecordingParseEnvironment env;
	env.operands_registered = false;

	EXPECT_TRUE(Parse(env, L"1") == nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestCompoundBuildsTheTargetOperatorRhsExpression()
{
	RecordingParseEnvironment env;
	CompoundAssignment compound;
	compound.target = L"$x";
	compound.op = L"+";

	const std::unique_ptr<CommandListExpression> expression
			= ParseCompoundCommandExpression(env, compound, L"1 + 1", &ini_namespace, nullptr);

	EXPECT_TRUE(expression != nullptr);
	EXPECT_EQ(EvaluateParsed(*expression), 4.0f);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestCompoundWarnsWithTheTextTheErrorBelongsTo()
{
	RecordingParseEnvironment env;
	CompoundAssignment compound;
	compound.target = L"$nothing";
	compound.op = L"+";

	EXPECT_TRUE(ParseCompoundCommandExpression(env, compound, L"1", &ini_namespace, nullptr) == nullptr);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message.find(L"Syntax Error: $nothing\n") == 0);

	env.warnings.clear();
	compound.target = L"$x";

	EXPECT_TRUE(ParseCompoundCommandExpression(env, compound, L"$nothing", &ini_namespace, nullptr) == nullptr);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message.find(L"Syntax Error: $nothing\n") == 0);
}

static void TestOptimiseFoldsConstantsAndKeepsTheValue()
{
	RecordingParseEnvironment env;

	const std::unique_ptr<CommandListExpression> expression = Parse(env, L"1 + 2 * 3");
	float value = 0;

	EXPECT_TRUE(expression != nullptr);
	EXPECT_TRUE(expression->static_evaluate(&value));
	EXPECT_EQ(value, 7.0f);

	expression->optimise();
	value = 0;

	EXPECT_TRUE(expression->static_evaluate(&value));
	EXPECT_EQ(value, 7.0f);
	EXPECT_EQ(expression->evaluate(nullptr), 7.0f);
}

static void TestOverrideConditionKeepsTheTreeOnly()
{
	RecordingParseEnvironment env;
	ExpressionNodePtr condition;

	EXPECT_TRUE(ParseOverrideCondition(env, L"$x * 2", &ini_namespace, &condition));
	EXPECT_TRUE(condition != nullptr);
	EXPECT_EQ(condition->evaluate(nullptr), 4.0f);
}

static void TestOverrideConditionKeepsThePreviousOneOnFailure()
{
	RecordingParseEnvironment env;
	ExpressionNodePtr condition;

	EXPECT_TRUE(ParseOverrideCondition(env, L"$x", &ini_namespace, &condition));

	const ExpressionNodePtr previous = condition;

	EXPECT_TRUE(!ParseOverrideCondition(env, L"$nothing", &ini_namespace, &condition));
	EXPECT_TRUE(condition == previous);
	EXPECT_EQ(env.warnings.size(), 1u);
}

static void TestIniExpressions()
{
	RecordingParseEnvironment env;
	static std::vector<std::wstring> warnings, logs;
	warnings.clear();
	logs.clear();
	const auto warn = [](const std::wstring &message) { warnings.push_back(message); };
	const auto log = [](const std::wstring &message) { logs.push_back(message); };

	float value = 0;
	EXPECT_TRUE(ParseIniFloat(env, ini_namespace, L"Constants", L"$var", L"1.5", value, true, warn));
	EXPECT_EQ(value, 1.5f);
	EXPECT_TRUE(ParseIniFloat(env, ini_namespace, L"Constants", L"$var", L"1 + 2 * 3", value, true, warn));
	EXPECT_EQ(value, 7.0f);
	EXPECT_TRUE(CheckIncludeCondition(env, L"1 + 2", ini_namespace, log, warn));
	EXPECT_TRUE(CheckIncludeCondition(env, L"random(1) < 1", ini_namespace, log, warn));
	EXPECT_FALSE(CheckIncludeCondition(env, L"0", ini_namespace, log, warn));
	EXPECT_EQ(logs.back(), std::wstring(L"        condition = false, skipping \"mod\"\n"));
	EXPECT_TRUE(warnings.empty());
	EXPECT_FALSE(ParseIniFloat(env, ini_namespace, L"Constants", L"$var", L"bad", value, true, warn));
	EXPECT_EQ(warnings.back(), std::wstring(L"Unable to parse floating-point expression for \"$var\": \"bad\"\n - [Constants] @ [mod]\n"));
	EXPECT_FALSE(CheckIncludeCondition(env, L"bad", ini_namespace, log, warn));
	EXPECT_EQ(warnings.back(), std::wstring(L"Unable to parse include condition: bad\n - [mod]\n"));
}

int main()
{
	TestOperandsResolveThroughTheEnvironmentRegistry();
	TestUnknownOperandWarnsWithTheCaret();
	TestCaretIsIndentedUnderTheErrorPosition();
	TestUnregisteredOperandsFailWithoutAWarning();
	TestCompoundBuildsTheTargetOperatorRhsExpression();
	TestCompoundWarnsWithTheTextTheErrorBelongsTo();
	TestOptimiseFoldsConstantsAndKeepsTheValue();
	TestOverrideConditionKeepsTheTreeOnly();
	TestOverrideConditionKeepsThePreviousOneOnFailure();
	TestIniExpressions();
	return 0;
}
