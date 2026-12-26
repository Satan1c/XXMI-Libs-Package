#include "Script/Commands/ParseEnvironment.h"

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

	const std::shared_ptr<ScriptCommand> shared(std::move(command));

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

namespace xxmi {

std::wstring JoinText(const std::initializer_list<std::wstring_view> parts)
{
	std::wstring text;

	for (const std::wstring_view part : parts)
		text.append(part);

	return text;
}

void WarnLine(ParseEnvironment &environment, const std::wstring *ini_namespace,
		const std::initializer_list<std::wstring_view> parts)
{
	environment.Warn(JoinText(parts) + environment.LineSuffix(ini_namespace), false);
}

bool WarnUnknownCopyWords(ParseEnvironment &environment, const std::vector<std::wstring> &words, const bool src_found)
{
	if (words.empty() || (!src_found && words.size() == 1))
		return false;

	for (const std::wstring &word : words)
		environment.Warn(L"WARNING: Unknown option: " + word + L"\n", false);

	return true;
}

}

namespace xxmi {

OptionWord NextOptionWord(const std::wstring &text, size_t &pos)
{
	while (pos < text.size() && text[pos] == L' ')
		pos++;

	const size_t start = pos;
	while (pos < text.size() && text[pos] != L' ')
		pos++;

	std::wstring word = text.substr(start, pos - start);
	if (pos < text.size())
		pos++;

	return {std::move(word), start};
}

}
