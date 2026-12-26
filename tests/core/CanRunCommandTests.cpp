#include "Core/Commands/ScriptCommands.h"
#include "Core/Runtime/ScriptRuntime.h"

#include <cassert>
#include <memory>

using namespace xxmi;

namespace {

class WantedCommand : public ScriptCommand {
public:
	void run(ExecutionContext &) override {}
};

bool IsWanted(ScriptCommand &command)
{
	return dynamic_cast<WantedCommand*>(&command) != nullptr;
}

bool CanRunWanted(ScriptProgram &program)
{
	return CanRunCommand({&program}, IsWanted);
}

void AddRun(ScriptProgram &program, ExplicitCommandListSection &section)
{
	auto run = std::make_shared<RunExplicitCommandList>();
	run->command_list_section = &section;
	program.commands.push_back(std::move(run));
}

void TestFindsACommandOfAnyProgram()
{
	ScriptProgram with, without;
	with.commands.push_back(std::make_shared<WantedCommand>());
	without.commands.push_back(std::make_shared<SkipCommand>(L"Section"));

	assert(CanRunWanted(with));
	assert(!CanRunWanted(without));
	assert(CanRunCommand({&without, &with}, IsWanted));
}

void TestFindsACommandInNestedPrograms()
{
	ExplicitCommandListSection section;
	ScriptProgram runs, links;
	AddRun(runs, section);
	links.commands.push_back(std::make_shared<RunLinkedCommandList>(&runs));
	assert(!CanRunWanted(links));

	section.post_command_list.commands.push_back(std::make_shared<WantedCommand>());
	assert(CanRunWanted(links));
}

void TestFindsACommandInAnIfBranch()
{
	ScriptProgram program;
	auto branches = std::make_shared<IfCommand>(L"Section");
	branches->true_commands_pre = std::make_shared<ScriptProgram>();
	program.commands.push_back(branches);
	assert(!CanRunWanted(program));

	branches->false_commands_post = std::make_shared<ScriptProgram>();
	branches->false_commands_post->commands.push_back(std::make_shared<WantedCommand>());
	assert(CanRunWanted(program));
}

void TestStopsAtACycle()
{
	ExplicitCommandListSection first, second;
	AddRun(first.command_list, second);
	AddRun(second.command_list, first);

	assert(!CanRunWanted(first.command_list));
}

void TestAListFilledAtRunTimeMayHoldAnyCommand()
{
	ExplicitCommandListSection section;
	section.command_list.runtime_populated = true;
	ScriptProgram program;
	AddRun(program, section);

	assert(CanRunWanted(program));
}

}

int main()
{
	TestFindsACommandOfAnyProgram();
	TestFindsACommandInNestedPrograms();
	TestFindsACommandInAnIfBranch();
	TestStopsAtACycle();
	TestAListFilledAtRunTimeMayHoldAnyCommand();
}
