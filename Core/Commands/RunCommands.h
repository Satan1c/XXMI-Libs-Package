#pragma once

// Portable command-list execution commands moved from
// Graphics/DirectX11/Commands/CommandList.cpp (RunExplicitCommandList,
// RunLinkedCommandList).
// The nested lists run through RunScriptProgram with the backend observer, so profiling sees them.

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"
#include "../Runtime/RuntimeBackend.h"
#include "../Runtime/ScriptProgram.h"
#include "../Runtime/ScriptRuntime.h"

#include <string>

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
		bool saved_post;

		// The original logged "%S\n" (CommandList.cpp);
		// ScriptLog carries the whole line, so the newline belongs to the string:
		context.ScriptLogLine(ini_line);

		if (run_pre_and_post_together) {
			saved_post = context.post;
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

	RunLinkedCommandList(ScriptProgram *link) :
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