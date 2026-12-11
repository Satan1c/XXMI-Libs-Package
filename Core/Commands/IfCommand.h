#pragma once

// Portable if/else command moved from Graphics/DirectX11/Commands/CommandList.cpp
// (IfCommand:5875). The condition is a portable xxmi::Expression; the DX11
// adapter feeds it a CommandListExpression.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Commands/FlowControl.h"
#include "../../Script/Expressions/Expression.h"
#include "../../Script/Runtime/ScriptRuntime.h"

#include <string>

namespace xxmi {

class IfCommand : public ScriptCommand, public ConditionalBranches {
public:
	Expression *expression;
	std::wstring section;

	IfCommand(const wchar_t *section, bool else_if = false) :
		ConditionalBranches(else_if),
		expression(nullptr),
		section(section)
	{}

	// Default constructor for use as a member of a wrapper command that
	// configures the portable instance field by field at run time.
	IfCommand() :
		ConditionalBranches(false),
		expression(nullptr)
	{}

	void run(ExecutionContext &context) override
	{
		if (expression->evaluate(context)) {
			context.ScriptLog((ini_line + L": true {\n").c_str());
			context.extra_indent++;
			RunScriptProgram(BranchForPhase(context, *true_commands_pre, *true_commands_post), context, false);
			context.extra_indent--;
			context.ScriptLog(L"} endif\n");
		} else {
			context.ScriptLog((ini_line + L": false\n").c_str());
			if (!has_nested_else_if) {
				context.ScriptLog((L"[" + section + L"] else {\n").c_str());
				context.extra_indent++;
			}
			RunScriptProgram(BranchForPhase(context, *false_commands_pre, *false_commands_post), context, false);
			if (!has_nested_else_if) {
				context.extra_indent--;
				context.ScriptLog(L"} endif\n");
			}
		}
	}
};

}