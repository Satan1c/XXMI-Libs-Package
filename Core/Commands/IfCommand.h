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

// The run logic takes everything it reads as arguments.
// A backend command that owns the branches calls it directly,
// instead of mirroring them into a second IfCommand on every run.
inline void RunIf(ExecutionContext &context, Expression &expression, const ConditionalBranches &branches,
		const std::wstring &section, const std::wstring &ini_line)
{
	const bool logging = context.ScriptLogEnabled();

	if (expression.evaluate(context)) {
		if (logging)
			context.ScriptLog((ini_line + L": true {\n").c_str());
		context.extra_indent++;
		RunScriptProgram(BranchForPhase(context, *branches.true_commands_pre, *branches.true_commands_post), context, false);
		context.extra_indent--;
		context.ScriptLog(L"} endif\n");
	} else {
		if (logging)
			context.ScriptLog((ini_line + L": false\n").c_str());
		if (!branches.has_nested_else_if) {
			if (logging)
				context.ScriptLog((L"[" + section + L"] else {\n").c_str());
			context.extra_indent++;
		}
		RunScriptProgram(BranchForPhase(context, *branches.false_commands_pre, *branches.false_commands_post), context, false);
		if (!branches.has_nested_else_if) {
			context.extra_indent--;
			context.ScriptLog(L"} endif\n");
		}
	}
}

class IfCommand : public ScriptCommand, public ConditionalBranches {
public:
	Expression *expression;
	std::wstring section;

	IfCommand(const wchar_t *section, bool else_if = false) :
		ConditionalBranches(else_if),
		expression(nullptr),
		section(section)
	{}

	void run(ExecutionContext &context) override
	{
		RunIf(context, *expression, *this, section, ini_line);
	}
};

}