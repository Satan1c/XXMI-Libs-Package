#include "FixedKeywordParse.h"

#include <cwchar>

#include "../../Core/Commands/FlowCommands.h"

using std::wstring;

namespace xxmi {

namespace {

bool IsHandling(const wchar_t *key, const wstring &value, const wchar_t *keyword)
{
	return !wcscmp(key, L"handling") && value == keyword;
}

bool AddSkip(const wchar_t *section, const wchar_t *key, const wstring &value, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	// Skip only makes sense in pre command lists, since it needs to run before the original draw call.
	return AddCommandToList(environment, std::make_unique<SkipCommand>(section), PreListDefault(lists), section, key, &value);
}

// Aborts the current command list and any command lists that called it,
// e.g. with checktextureoverride = oD to abort when a specific depth target is in use.
// Unlike skip it defaults to both the pre and post lists.
bool AddAbort(const wchar_t *section, const wchar_t *key, const wstring &value, const CommandListTargets &lists,
		ParseEnvironment &environment)
{
	return AddCommandToList(environment, std::make_unique<AbortCommand>(section), lists, section, key, &value);
}

bool AddPreListCommand(std::unique_ptr<ScriptCommand> command, const wchar_t *section, const wchar_t *key,
		const wstring &value, const CommandListTargets &lists, ParseEnvironment &environment)
{
	return AddCommandToList(environment, std::move(command), PreListDefault(lists), section, key, &value);
}

}

bool ParseFixedKeywordCommand(const wchar_t *section, const wchar_t *key, const wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	if (IsHandling(key, value, L"skip"))
		return AddSkip(section, key, value, lists, environment);

	if (IsHandling(key, value, L"abort"))
		return AddAbort(section, key, value, lists, environment);

	if (!wcscmp(key, L"special") && value == L"draw_3dmigoto_overlay")
		return AddPreListCommand(factory.CreateOverlayDraw(section), section, key, value, lists, environment);

	if (value == L"snapshotinitialtextures")
		return AddPreListCommand(factory.CreateSnapshotInitialTextures(), section, key, value, lists, environment);

	if (value == L"restoreinitialtextures")
		return AddPreListCommand(factory.CreateRestoreInitialTextures(), section, key, value, lists, environment);

	return false;
}

}
