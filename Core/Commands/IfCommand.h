#pragma once

// Portable if/else command moved from Graphics/DirectX11/Commands/CommandList.cpp
// (IfCommand). The condition is a portable xxmi::Expression the command owns.

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"
#include "../Runtime/FlowControl.h"
#include "../Runtime/RuntimeBackend.h"
#include "../Expressions/Expression.h"
#include "../Runtime/ScriptRuntime.h"

#include <memory>
#include <string>

namespace xxmi {

// The run logic takes everything it reads as arguments.
// A backend command that owns the branches calls it directly,
// instead of mirroring them into a second IfCommand on every run.
inline void RunIf(ExecutionContext &context, Expression &expression, const ConditionalBranches &branches,
		const std::wstring &section, const std::wstring &ini_line, ScriptRunObserver *observer = nullptr)
{
	const bool logging = context.ScriptLogEnabled();

	if (expression.evaluate(context)) {
		if (logging)
			context.ScriptLog((ini_line + L": true {\n").c_str());
		context.extra_indent++;
		RunScriptProgram(BranchForPhase(context, *branches.true_commands_pre, *branches.true_commands_post), context, false, observer);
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
		RunScriptProgram(BranchForPhase(context, *branches.false_commands_pre, *branches.false_commands_post), context, false, observer);
		if (!branches.has_nested_else_if) {
			context.extra_indent--;
			context.ScriptLog(L"} endif\n");
		}
	}
}

class IfCommand : public ScriptCommand, public ConditionalBranches {
public:
	std::unique_ptr<Expression> expression;
	std::wstring section;

	// Filled by the load-time noop pass, which asks for the same constant on every sweep:
	bool static_evaluated = false;
	bool is_static = false;
	float static_val = 0.0f;

	explicit IfCommand(const wchar_t *section, const bool else_if = false) :
		ConditionalBranches(else_if),
		section(section)
	{}

	void run(ExecutionContext &context) override
	{
		RunIf(context, *expression, *this, section, ini_line, ScriptObserver());
	}
};

}