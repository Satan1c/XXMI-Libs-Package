#pragma once

#include <cstdint>
#include <forward_list>
#include <memory>
#include <vector>

#include "../Commands/ScriptCommand.h"
#include "../Variables/VariableStorage.h"
#include "LoadGate.h"

namespace xxmi {

class ScriptProgram {
public:
	// Using vector of pointers to allow mixed types, and shared_ptr to handle
	// destruction of each object:
	typedef std::vector<std::shared_ptr<ScriptCommand>> Commands;
	Commands commands;

	// For local/static variables. These are only used in the main pre
	// command list as the post command list and any sub command lists (if
	// blocks, etc) shares the same local variables and scope object as the
	// pre list. static_vars used to hold the variables in the pre command
	// list so they can be freed along with the command list, but at
	// runtime they are accessed directly by pointer. forward_list is used
	// because it doesn't invalidate pointers on insertion like vectors do.
	std::forward_list<ScriptVariable> static_vars;
	VariableScope *scope = nullptr;

	// For performance metrics:
	std::wstring ini_section;
	bool post = false;
	std::int64_t time_spent_inclusive = 0;
	std::int64_t time_spent_exclusive = 0;
	unsigned executions = 0;
	unsigned profiling_generation = 0;

	bool runtime_populated = false;

	// Shared, because a program is copied by value in places (key overrides):
	std::shared_ptr<LoadGate> load_gate;

	void clear();

	bool SetSourceCommandList(ScriptProgram* source);
	ScriptProgram* ResolveCommandList();
	bool noop();
	// What the runtime skips: a list that resolves to no commands, runtime populated or not.
	bool empty();

private:
	ScriptProgram* source_command_list = nullptr;
};

}
