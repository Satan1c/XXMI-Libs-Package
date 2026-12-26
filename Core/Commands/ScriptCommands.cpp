#include "Core/Commands/ScriptCommands.h"
#include <cassert>
#include <unordered_set>

namespace xxmi {

void CopyCommandListCommand::run(ExecutionContext &context)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (failed_root) {
		if (src && failed_root != src->command_list.ResolveCommandList())
			failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	// The original logged "%S\n" (CommandList.cpp);
	// ScriptLog carries the whole line, so the newline belongs to the string:
	context.ScriptLogLine(ini_line);

	if (!dst->command_list.SetSourceCommandList(src ? &src->command_list : nullptr)) {
		if (!src) {
			assert(false); // Should never happen.
			return;
		}
		if (warn)
			warn((L"Ignoring cyclic command list reference `" + dst->command_list.ini_section
				+ L"` <=> `" + src->command_list.ini_section + L"`\n").c_str());
		// Cyclic reference encountered. Enter "failed" state.
		failed_root = src->command_list.ResolveCommandList();
		return;
	}

	if (!dst->post_command_list.SetSourceCommandList(src ? &src->post_command_list : nullptr)) {
		if (!src) {
			assert(false); // Should never happen.
			return;
		}
		if (warn)
			warn((L"Ignoring cyclic command list reference `" + dst->post_command_list.ini_section
				+ L"` <=> `" + src->post_command_list.ini_section + L"`\n").c_str());
		// Cyclic reference encountered. Enter "failed" state.
		failed_root = src->command_list.ResolveCommandList();  // Both pre and post are synced.
	}
}

namespace {

class CommandSearch {
public:
	explicit CommandSearch(const std::function<bool(ScriptCommand&)> &matches) :
		matches(matches)
	{}

	bool FindIn(ScriptProgram &program)
	{
		if (program.runtime_populated)
			return true;

		// Command lists may run each other in a cycle:
		if (!visited.insert(&program).second)
			return false;

		for (const auto &command : program.commands) {
			if (matches(*command) || FindInNested(*command))
				return true;
		}

		return false;
	}

private:
	const std::function<bool(ScriptCommand&)> &matches;
	std::unordered_set<ScriptProgram*> visited;

	bool FindInNested(ScriptCommand &command)
	{
		bool found = false;
		ForEachNestedProgram(command, [&](ScriptProgram &program) { found = found || FindIn(program); });

		return found;
	}
};

}

bool CanRunCommand(const std::initializer_list<ScriptProgram*> programs, const std::function<bool(ScriptCommand&)> &matches)
{
	CommandSearch search(matches);

	for (ScriptProgram *program : programs) {
		if (search.FindIn(*program))
			return true;
	}

	return false;
}

}
