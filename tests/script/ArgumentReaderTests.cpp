#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/TargetSpecs.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>
#include <vector>

using namespace xxmi;

namespace {

using RecordingEnvironment = RecordingParseEnvironment;

const std::wstring ini_namespace = L"ns";

}

static void TestTokensAndSeparators()
{
	RecordingEnvironment env;
	const std::wstring input = L"alpha  beta,gamma";
	ArgumentReader args(L"cmd", input, L"Section", &ini_namespace, nullptr, env);
	std::wstring token;

	EXPECT_TRUE(args.GetToken(&token));
	EXPECT_TRUE(token == L"alpha");
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));
	EXPECT_TRUE(args.GetToken(&token));
	EXPECT_TRUE(token == L"beta");
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Comma));
	EXPECT_TRUE(args.GetToken(&token));
	EXPECT_TRUE(token == L"gamma");
	EXPECT_TRUE(args.Finished());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestArgumentModeKeepsSpaces()
{
	RecordingEnvironment env;
	const std::wstring input = L"a + b, c";
	ArgumentReader args(L"cmd", input, L"Section", &ini_namespace, nullptr, env);
	std::wstring token;

	EXPECT_TRUE(args.GetToken(&token, ArgumentReader::PeekMode::Argument));
	EXPECT_TRUE(token == L"a + b");
}

static void TestNumbers()
{
	RecordingEnvironment env;
	const std::wstring input = L"1.5 0xff bad";
	ArgumentReader args(L"cmd", input, L"Section", &ini_namespace, nullptr, env);
	float number = 0;
	uint64_t hash = 0;

	EXPECT_TRUE(args.GetFloat(&number));
	EXPECT_EQ(number, 1.5f);
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));
	EXPECT_TRUE(args.GetHash(&hash));
	EXPECT_EQ(hash, 0xFFu);
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));
	EXPECT_FALSE(args.GetFloat(&number));
	EXPECT_TRUE(args.Error() == L"Invalid float: bad");
}

static void TestFailReportsFirstErrorWithCaret()
{
	RecordingEnvironment env;
	const std::wstring input = L"one two";
	ArgumentReader args(L"cmd", input, L"Section", &ini_namespace, nullptr, env);
	std::wstring token;

	EXPECT_TRUE(args.GetToken(&token));
	EXPECT_FALSE(args.Finished());
	EXPECT_FALSE(args.ConsumeSeparator(SeparatorMode::Comma));
	EXPECT_FALSE(args.Fail());

	// The prefix is 32 characters and the error sits at offset 4, past "one ".
	const size_t caret_column = 32 + 4;

	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
	EXPECT_TRUE(env.warnings[0].message ==
		L"Syntax Error in `cmd` command: `one two`\n" + std::wstring(caret_column, L' ') +
		L"^ Unexpected trailing input\n  [Section] @ [ns]\n");
}

static void TestUnbalancedAndUnterminated()
{
	RecordingEnvironment env;
	const std::wstring open = L"f(1";
	const std::wstring quoted = L"\"open";
	std::wstring token;

	ArgumentReader brackets(L"cmd", open, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(brackets.GetToken(&token));
	EXPECT_TRUE(brackets.Error() == L"Unbalanced brackets");

	ArgumentReader string(L"cmd", quoted, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(string.GetToken(&token));
	EXPECT_TRUE(string.Error() == L"Unterminated string literal");

	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnterminatedBracketInTargetIsReported()
{
	RecordingEnvironment env;
	const std::wstring open_paren_inside_brackets = L"resourcebuf[(])";
	const std::wstring quoted_paren = L"resourcebuf[\"(\"]";
	ParsedResourceTarget target;
	ParsedFilterTarget filter;

	ArgumentReader crossed(L"cmd", open_paren_inside_brackets, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(crossed.GetParsedTarget(&target, true, ArgumentReader::PeekMode::Token, true, false));
	EXPECT_TRUE(crossed.Error() == L"Unterminated bracket expression");

	ArgumentReader quoted(L"cmd", quoted_paren, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(quoted.GetParsedTarget(&target, true, ArgumentReader::PeekMode::Token, true, false));
	EXPECT_TRUE(quoted.Error() == L"Unterminated bracket expression");

	ArgumentReader filter_reader(L"cmd", quoted_paren, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(filter_reader.GetParsedFilter(&filter, true, ArgumentReader::PeekMode::Token, true));
	EXPECT_TRUE(filter_reader.Error() == L"Unterminated bracket expression");
}

static void TestDebugTrace()
{
	RecordingEnvironment env;
	const std::wstring input = L"x";
	ArgumentReader args(L"cmd", input, L"S", &ini_namespace, nullptr, env);
	std::wstring token;
	args.GetToken(&token);

	EXPECT_EQ(env.debug_lines.size(), 2u);
	EXPECT_TRUE(env.debug_lines[0] == L"Parsing `cmd` arguments: \"x\"\n");
	EXPECT_TRUE(env.debug_lines[1] == L"  Token: 'x'\n");
}

static void TestVariables()
{
	RecordingEnvironment env;
	command_list_globals.insert({L"$known", ScriptVariable(L"$known", 3.0f, VariableFlags::NONE)});
	command_list_globals.insert({L"$fixed", ScriptVariable(L"$fixed", 1.0f, VariableFlags::LOCKED)});
	const std::wstring input = L"$known $fixed";
	ArgumentReader args(L"cmd", input, L"Section", &ini_namespace, nullptr, env);
	ScriptVariable* var = nullptr;

	EXPECT_TRUE(args.GetVariable(var, false));
	EXPECT_TRUE(var && var->fval == 3.0f);
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));

	EXPECT_FALSE(args.GetVariable(var, false));
	EXPECT_TRUE(var && (var->flags & VariableFlags::LOCKED));
	EXPECT_TRUE(args.Error() == L"Unable to assign value to <locked> variable: $fixed");
}

static void TestVariableErrors()
{
	RecordingEnvironment env;
	command_list_globals.insert({L"$known", ScriptVariable(L"$known", 3.0f, VariableFlags::NONE)});
	ScriptVariable* var = nullptr;

	const std::wstring missing = L"$missing";
	ArgumentReader global(L"cmd", missing, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(global.GetVariable(var, false));
	EXPECT_TRUE(global.Error() == L"Unknown global variable: $missing");

	const std::wstring pool = L"$poolfoo[0]";
	ArgumentReader pool_key(L"cmd", pool, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(pool_key.GetVariable(var, false));
	EXPECT_TRUE(pool_key.Error() == L"Pool variables are not supported here: $poolfoo[0]");

	VariableScope scope;
	scope.emplace_front();
	ArgumentReader local(L"cmd", missing, L"S", &ini_namespace, &scope, env);
	EXPECT_FALSE(local.GetVariable(var, false));
	EXPECT_TRUE(local.Error() == L"Unknown variable: $missing");

	const std::wstring plain = L"plain";
	ArgumentReader notation(L"cmd", plain, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(notation.GetVariable(var, false));
	EXPECT_TRUE(notation.Error() == L"Expected variable, got: plain");

	// Only a source must be a bare name: the source form rejects trailing operators.
	const std::wstring sum = L"$known+1";
	ArgumentReader source(L"cmd", sum, L"S", &ini_namespace, nullptr, env);
	EXPECT_FALSE(source.GetVariable(var, true));
	EXPECT_TRUE(source.Error() == L"Invalid variable: $known+1");
}

int main()
{
	TestTokensAndSeparators();
	TestArgumentModeKeepsSpaces();
	TestNumbers();
	TestFailReportsFirstErrorWithCaret();
	TestUnbalancedAndUnterminated();
	TestUnterminatedBracketInTargetIsReported();
	TestDebugTrace();
	TestVariables();
	TestVariableErrors();
	return 0;
}
