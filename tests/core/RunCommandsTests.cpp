#include "../../Core/Commands/RunCommands.h"
#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Runtime/ScriptProgram.h"

#include <cassert>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	std::vector<std::wstring> logs;
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
};

// A command that records that it ran:
class MarkerCommand : public ScriptCommand {
public:
	int *counter;
	explicit MarkerCommand(int *counter) : counter(counter) {}
	void run(ExecutionContext &) override { (*counter)++; }
};
}

int main()
{
	int runs = 0;
	ScriptProgram program;
	program.commands.push_back(std::make_shared<MarkerCommand>(&runs));

	// RunLinked:
	RunLinkedCommandList linked(&program);
	LogContext ctx;
	linked.run(ctx);
	assert(runs == 1);
	// linked.run calls RunScriptProgram with recursive=false:
	assert(ctx.recursion == 0);

	// RunExplicit, single phase:
	ExplicitCommandListSection section;
	section.command_list.commands.push_back(std::make_shared<MarkerCommand>(&runs));
	section.post_command_list.commands.push_back(std::make_shared<MarkerCommand>(&runs));

	RunExplicitCommandList explicit_cmd;
	explicit_cmd.command_list_section = &section;

	LogContext ctx2;
	ctx2.post = false;
	explicit_cmd.run(ctx2);
	assert(runs == 2); // main only

	LogContext ctx3;
	ctx3.post = true;
	explicit_cmd.run(ctx3);
	assert(runs == 3); // post only

	// run_pre_and_post_together:
	explicit_cmd.run_pre_and_post_together = true;
	LogContext ctx4;
	explicit_cmd.run(ctx4);
	assert(runs == 5); // main + post, post restored to false->saved
	assert(ctx4.post == false);

	// The run logs its ini line before the nested lists run:
	explicit_cmd.ini_line = L"[Run] run = Section";
	LogContext ctx5;
	explicit_cmd.run(ctx5);
	assert(ctx5.logs.size() == 1 && ctx5.logs[0] == L"[Run] run = Section\n");

	// The load-time pass drops a command whose lists are empty:
	assert(!linked.noop());
	ScriptProgram empty;
	assert(RunLinkedCommandList(&empty).noop());
	assert(!explicit_cmd.noop(false));
	ExplicitCommandListSection empty_section;
	RunExplicitCommandList empty_cmd;
	empty_cmd.command_list_section = &empty_section;
	assert(empty_cmd.noop(false) && empty_cmd.noop(true));
}