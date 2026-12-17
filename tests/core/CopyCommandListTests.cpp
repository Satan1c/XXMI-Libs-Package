#include "../../Core/Commands/CopyCommandList.h"
#include "../../Core/Commands/RunCommands.h"
#include "../../Core/Runtime/ExecutionContext.h"

#include <cassert>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	std::vector<std::wstring> logs;
	std::vector<std::wstring> warnings;
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
};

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
	ScriptProgram source;
	source.commands.push_back(std::make_shared<MarkerCommand>(&runs));
	ScriptProgram source_post;
	source_post.commands.push_back(std::make_shared<MarkerCommand>(&runs));

	ExplicitCommandListSection dst_section;
	ExplicitCommandListSection src_section;
	src_section.command_list = source;
	src_section.post_command_list = source_post;

	CopyCommandListCommand copy;
	copy.dst = &dst_section;
	copy.src = &src_section;

	LogContext ctx;
	copy.run(ctx);
	// SetSourceCommandList stores the resolved root of src->command_list,
	// i.e. the section's own copy (verified in scratch), not the local object:
	assert(dst_section.command_list.ResolveCommandList() == &src_section.command_list);
	assert(dst_section.post_command_list.ResolveCommandList() == &src_section.post_command_list);

	// The copy destination has no commands of its own - it resolves to the
	// source, whose commands run:
	ScriptProgram *resolved = dst_section.command_list.ResolveCommandList();
	assert(resolved == &src_section.command_list);
	resolved->commands[0]->run(ctx);
	assert(runs == 1);
}
