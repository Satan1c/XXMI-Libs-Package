#pragma once

#include "Core/Commands/ScriptCommand.h"
#include "Core/Runtime/ScriptRuntime.h"
#include <string>
#include <functional>
#include <initializer_list>
#include "Core/Expressions/Expressions.h"
#include <memory>
#include "Core/State/CoreState.h"
#include "Core/Variables/Variables.h"
#include <cstddef>

// Portable control-flow commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (SkipCommand, AbortCommand).
// Logging routes through the ExecutionContext::ScriptLog hook
// (wide string) so no D3D context is required.



namespace xxmi {

class SkipCommand : public ScriptCommand {
public:
	std::wstring ini_section;

	explicit SkipCommand(std::wstring section) :
		ini_section(std::move(section))
	{}

	void run(ExecutionContext &context) override
	{
		if (context.ScriptLogEnabled())
			context.ScriptLog((L"[" + ini_section + L"] handling = skip\n").c_str());

		if (!context.SkipDraw() && context.ScriptLogEnabled())
			context.ScriptLog(L"  No active draw call to skip\n");
	}
};

class AbortCommand : public ScriptCommand {
public:
	std::wstring ini_section;

	explicit AbortCommand(std::wstring section) :
		ini_section(std::move(section))
	{}

	void run(ExecutionContext &context) override
	{
		if (context.ScriptLogEnabled())
			context.ScriptLog((L"[" + ini_section + L"] handling = abort\n").c_str());

		context.aborted = true;
	}
};

}

// Portable per-frame limit reset moved from Graphics/DirectX11/Commands/CommandList.cpp
// (ResetPerFrameLimitsCommand).
// The backend injects pointers to the shader/resource counters.



namespace xxmi {

class ResetPerFrameLimitsCommand : public ScriptCommand {
public:
	int *shader_executions;  // &shader->executions_this_frame, or nullptr
	int *resource_copies;    // &resource->copies_this_frame, or nullptr

	ResetPerFrameLimitsCommand() :
		shader_executions(nullptr),
		resource_copies(nullptr)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLogLine(ini_line);

		if (shader_executions)
			*shader_executions = 0;

		if (resource_copies)
			*resource_copies = 0;
	}
};

}

// Portable command-list copy moved from Graphics/DirectX11/Commands/CommandList.cpp
// (CopyCommandListCommand). Cycle detection is pure;
// the cycle warning is injected (the DX11 adapter routes it to LogOverlayW).



namespace xxmi {

struct ExplicitCommandListSection;

class CopyCommandListCommand : public ScriptCommand {
public:
	ExplicitCommandListSection *dst;
	ExplicitCommandListSection *src;

	// Set by the backend to surface cycle warnings (LogOverlayW there):
	std::function<void(const wchar_t*)> warn;

	// Enters "failed" state when recursively resolved SRC root is DST,
	// bailing on cyclic reference to avoid runtime overhead from warning spam:
	ScriptProgram *failed_root = nullptr;

	CopyCommandListCommand() :
		dst(nullptr),
		src(nullptr)
	{}

	void run(ExecutionContext &context) override;
};

}

// Portable command-list execution commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (RunExplicitCommandList, RunLinkedCommandList).
// The nested lists run through RunScriptProgram with the backend observer,
// so profiling sees them.



namespace xxmi {

// A section of an explicit command list: the main list plus its post list.
struct ExplicitCommandListSection
{
	ScriptProgram command_list;
	ScriptProgram post_command_list;
};

class RunExplicitCommandList : public ScriptCommand {
public:
	ExplicitCommandListSection *command_list_section;
	bool run_pre_and_post_together;

	RunExplicitCommandList() :
		command_list_section(nullptr),
		run_pre_and_post_together(false)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp);
		// ScriptLog carries the whole line, so the newline belongs to the string:
		context.ScriptLogLine(ini_line);

		if (run_pre_and_post_together) {
			const bool saved_post = context.post;
			context.post = false;
			RunScriptProgram(command_list_section->command_list, context, true, ScriptObserver());
			context.post = true;
			RunScriptProgram(command_list_section->post_command_list, context, true, ScriptObserver());
			context.post = saved_post;
		} else if (context.post)
			RunScriptProgram(command_list_section->post_command_list, context, true, ScriptObserver());
		else
			RunScriptProgram(command_list_section->command_list, context, true, ScriptObserver());
	}

	[[nodiscard]] bool noop(const bool post) const
	{
		if (run_pre_and_post_together)
			return command_list_section->command_list.noop()
				&& command_list_section->post_command_list.noop();

		if (post)
			return command_list_section->post_command_list.noop();
		return command_list_section->command_list.noop();
	}
};

class RunLinkedCommandList : public ScriptCommand {
public:
	ScriptProgram *link;

	explicit RunLinkedCommandList(ScriptProgram *link) :
		link(link)
	{}

	void run(ExecutionContext &context) override
	{
		RunScriptProgram(*link, context, false, ScriptObserver());
	}

	[[nodiscard]] bool noop() const
	{
		return link->noop();
	}
};

}

// Portable if/else command moved from Graphics/DirectX11/Commands/CommandList.cpp
// (IfCommand). The condition is a portable xxmi::Expression the command owns.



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

// Calls visit for each program the command can run as part of the list it is in:
// both phases of a command list, a linked list or the branches of an if.
template <typename Visit>
void ForEachNestedProgram(ScriptCommand &command, Visit visit)
{
	if (auto *run = dynamic_cast<RunExplicitCommandList*>(&command)) {
		if (run->command_list_section) {
			visit(run->command_list_section->command_list);
			visit(run->command_list_section->post_command_list);
		}
	} else if (const auto *link = dynamic_cast<RunLinkedCommandList*>(&command)) {
		visit(*link->link);
	} else if (const auto *branches = dynamic_cast<IfCommand*>(&command)) {
		for (const auto &branch : {branches->true_commands_pre, branches->true_commands_post,
				branches->false_commands_pre, branches->false_commands_post}) {
			if (branch)
				visit(*branch);
		}
	}
}

// Whether the programs can run a command that matches, through every program nested in them.
// True as well if they run a list that is filled at run time, since its commands are not known yet.
bool CanRunCommand(std::initializer_list<ScriptProgram*> programs, const std::function<bool(ScriptCommand&)> &matches);

}

// Portable assignment commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (ParamOverride, VariableAssignment).
// The param storage comes from the backend seam (ScriptRuntime.h) and the flags from core_state().



namespace xxmi {

class ParamOverride : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	std::size_t slot = 0;    // Core IniParamRef::slot()

	// Value formatter for the analyse_frame log lines.
	// The original used the backend log_float (CommandList.cpp), which the DX11 parser supplies.
	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		// Resolved on each run, so one instance is safe on several threads and under recursion:
		float *dest = IniParamSlot(slot);
		const float orig = *dest;

		// The original logged "%S\n" (CommandList.cpp);
		// ScriptLog carries the whole line, so the newline belongs to the string:
		context.ScriptLogLine(ini_line);

		float value;
		if (!EvaluateIniParamAssignment(*expression, context, &value))
			return;

		*dest = value;

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  ini param override = " + format_value(*dest) + L"\n").c_str());

		context.update_params |= *dest != orig;
	}
};

class VariableAssignment : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	ScriptVariable *var = nullptr;

	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		const float orig = var->fval;

		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLogLine(ini_line);

		var->fval = expression->evaluate(context);

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  = " + format_value(var->fval) + L"\n").c_str());

		if (var->flags & VariableFlags::PERSIST && var->fval != orig)
			core_state().config.user_config_dirty = true;
	}
};

}

// An ini param assignment to `param[index]` or `x[row]`, or to a range of them.



namespace xxmi {

class IndexedParamOverride : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	IndexedIniParam target;
	// Set for a compound assignment, where expression is only the right hand side:
	// a range evaluates it once and applies the operator to each element.
	std::shared_ptr<OperatorNode> compound_operator;

	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		int first, last;

		context.ScriptLogLine(ini_line);

		if (!target.Resolve(&context, &first, &last))
			return;

		float value;
		if (!EvaluateIniParamAssignment(*expression, context, &value))
			return;

		float result = value;
		for (int i = first; i <= last; ++i) {
			float &dest = target.At(i);

			result = compound_operator ? compound_operator->combine(dest, value) : value;
			context.update_params |= dest != result;
			dest = result;
		}

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  ini param override = " + format_value(result) + L"\n").c_str());
	}
};

}
