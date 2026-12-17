#include "FlowControlParse.h"

#include "../../Core/Commands/IfCommand.h"
#include "ExpressionParse.h"
#include "SectionWarning.h"

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t IF_KEYWORD_LENGTH = 3;
constexpr size_t ELIF_KEYWORD_LENGTH = 5;
constexpr size_t ELSE_IF_KEYWORD_LENGTH = 8;

// The branches are registered before the condition parses, as a failed condition leaves them registered too.
std::unique_ptr<IfCommand> ParseIfWithCondition(const wchar_t *section, const wstring &line, size_t keyword_length,
		bool else_if, const wstring *ini_namespace, ScriptProgram &pre_list, ParseEnvironment &environment)
{
	auto operation = std::make_unique<IfCommand>(section, else_if);
	wstring expression = line.substr(line.find_first_not_of(L" \t", keyword_length));

	environment.RegisterConditionalBranches(*operation);

	operation->expression = ParseCommandExpression(environment, expression, ini_namespace, pre_list.scope);
	if (!operation->expression)
		return nullptr;

	return operation;
}

bool ParseIf(const wchar_t *section, const wstring &line, const wstring *ini_namespace, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	auto operation = ParseIfWithCondition(section, line, IF_KEYWORD_LENGTH, false, ini_namespace, *lists.pre_list, environment);
	if (!operation)
		return false;

	// New scope level to isolate local variables:
	lists.pre_list->scope->emplace_front();

	return AddCommandToList(environment, std::move(operation), lists, section, line.c_str(), nullptr);
}

bool ParseElseIf(const wchar_t *section, const wstring &line, size_t keyword_length, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	auto operation = ParseIfWithCondition(section, line, keyword_length, true, ini_namespace, *lists.pre_list, environment);
	if (!operation)
		return false;

	// Clear deepest scope level to isolate local variables:
	lists.pre_list->scope->front().clear();

	// "else if" is implemented by nesting another if/endif inside the parent if command's else clause.
	// We add both an else placeholder and a nested IfCommand here, and will fix up the "endif" balance later.
	AddCommandToList(environment, factory.CreateElsePlaceholder(), lists, section, line.c_str(), nullptr);

	return AddCommandToList(environment, std::move(operation), lists, section, line.c_str(), nullptr);
}

bool ParseElse(const wchar_t *section, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	// Clear deepest scope level to isolate local variables:
	lists.pre_list->scope->front().clear();

	return AddCommandToList(environment, factory.CreateElsePlaceholder(), lists, section, L"else", nullptr);
}

bool ParseEndIf(const wchar_t *section, const wstring *ini_namespace, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	if (!CloseConditionalBranches(*lists.pre_list, false) ||
			(lists.post_list && !CloseConditionalBranches(*lists.post_list, true))) {
		WarnAtSection(environment, L"Statement \"endif\" missing \"if\"", section, ini_namespace);
		return false;
	}

	lists.pre_list->scope->pop_front();

	return true;
}

}

bool ParseFlowControlCommand(const wchar_t *section, const wstring &line, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	if (line.starts_with(L"if "))
		return ParseIf(section, line, ini_namespace, lists, environment);
	if (line.starts_with(L"elif "))
		return ParseElseIf(section, line, ELIF_KEYWORD_LENGTH, ini_namespace, lists, environment, factory);
	if (line.starts_with(L"else if "))
		return ParseElseIf(section, line, ELSE_IF_KEYWORD_LENGTH, ini_namespace, lists, environment, factory);
	if (line == L"else")
		return ParseElse(section, lists, environment, factory);
	if (line == L"endif")
		return ParseEndIf(section, ini_namespace, lists, environment);

	return false;
}

}
