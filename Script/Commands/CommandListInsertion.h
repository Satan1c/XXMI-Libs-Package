#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "../../Core/Runtime/ScriptProgram.h"
#include "ParseEnvironment.h"

namespace xxmi {

// The lists a parsed command may be added to, in the order the choice is made.
struct CommandListTargets {
	// Set when the user wrote "pre" or "post": the command goes there alone.
	ScriptProgram *explicit_list = nullptr;
	// The command's own default when the user did not choose.
	ScriptProgram *sensible_list = nullptr;
	// Without either of the above the command goes to the pre list and, when there is one, to the post list.
	ScriptProgram *pre_list = nullptr;
	ScriptProgram *post_list = nullptr;
};

// For a command that only makes sense before the draw call: the pre list is its default, whichever lists the line named.
inline CommandListTargets PreListDefault(CommandListTargets lists)
{
	lists.sensible_list = lists.pre_list;

	return lists;
}

// Records the ini line of the command when section and key are given, lets the backend finalise it, then adds it.
bool AddCommandToList(ParseEnvironment &environment, std::unique_ptr<ScriptCommand> command,
		const CommandListTargets &targets, const wchar_t *section, const wchar_t *key, const std::wstring *value);

}
