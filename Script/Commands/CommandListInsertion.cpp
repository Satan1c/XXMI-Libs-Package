#include "CommandListInsertion.h"

using std::wstring;

namespace xxmi {

namespace {

void RecordIniLine(ScriptCommand &command, const wchar_t *section, const wchar_t *key, const wstring *value)
{
	if (!section || !key)
		return;

	command.ini_line = L"[" + wstring(section) + L"] " + wstring(key);
	if (value)
		command.ini_line += L" = " + *value;
}

}

bool AddCommandToList(ParseEnvironment &environment, std::unique_ptr<ScriptCommand> command,
		const CommandListTargets &targets, const wchar_t *section, const wchar_t *key, const wstring *value)
{
	RecordIniLine(*command, section, key, value);

	environment.FinaliseCommand(*command);

	std::shared_ptr<ScriptCommand> shared(std::move(command));

	if (targets.explicit_list) {
		targets.explicit_list->commands.push_back(shared);
		return true;
	}

	if (targets.sensible_list) {
		targets.sensible_list->commands.push_back(shared);
		return true;
	}

	// The same command object sits in both lists: it is freed once both are gone.
	targets.pre_list->commands.push_back(shared);
	if (targets.post_list)
		targets.post_list->commands.push_back(shared);

	return true;
}

}
