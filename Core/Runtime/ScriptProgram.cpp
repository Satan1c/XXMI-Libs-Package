#include "ScriptProgram.h"

namespace xxmi {

void ScriptProgram::clear()
{
	commands.clear();
	static_vars.clear();
	load_gate.reset();
}

bool ScriptProgram::SetSourceCommandList(ScriptProgram* src)
{
	if (src == source_command_list)
		return true;

	if (!src)
	{
		source_command_list = nullptr;
		return true;
	}

	ScriptProgram* root = src->ResolveCommandList();

	// Prevent self-reference.
	if (root == this)
		return false;

	source_command_list = root;
	return true;
}

ScriptProgram* ScriptProgram::ResolveCommandList()
{
	return source_command_list ? source_command_list->ResolveCommandList() : this;
}

bool ScriptProgram::empty()
{
	return ResolveCommandList()->commands.empty();
}

bool ScriptProgram::noop()
{
	const ScriptProgram* resolved = ResolveCommandList();

	if (resolved->runtime_populated)
		return false;

	return resolved->commands.empty();
}

}
