#pragma once

// Portable command-list execution commands moved from
// Graphics/DirectX11/Commands/CommandList.cpp (RunExplicitCommandList:2134,
// RunLinkedCommandList:2174). They call RunScriptProgram directly (F8/F9);
// the D3D11 adapters keep observer instrumentation.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Runtime/ScriptProgram.h"
#include "../../Script/Runtime/ScriptRuntime.h"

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

		// The original logged "%S\n" (CommandList.cpp:2138); ScriptLog carries
		// the whole line, so the newline belongs to the string:
		context.ScriptLog((ini_line + L"\n").c_str());

		if (run_pre_and_post_together) {
			saved_post = context.post;
			context.post = false;
			RunScriptProgram(command_list_section->command_list, context);
			context.post = true;
			RunScriptProgram(command_list_section->post_command_list, context);
			context.post = saved_post;
		} else if (context.post)
			RunScriptProgram(command_list_section->post_command_list, context);
		else
			RunScriptProgram(command_list_section->command_list, context);
	}

	bool noop(bool post) const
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
		RunScriptProgram(*link, context, false);
	}
};

}