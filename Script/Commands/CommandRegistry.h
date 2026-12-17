#pragma once

#include <span>
#include <string>

namespace xxmi {

class ScriptProgram;
class CommandFactory;
class ParseEnvironment;

struct IniCommandLine {
	const wchar_t *section;
	const wchar_t *key;
	std::wstring *value;
	std::wstring *raw;
	ScriptProgram *destination;
	ScriptProgram *explicit_destination;
	ScriptProgram *pre;
	ScriptProgram *post;
	const std::wstring *name_space;
	CommandFactory *factory = nullptr;
	ParseEnvironment *environment = nullptr;
};

using CommandParser = bool (*)(const IniCommandLine &);

// Parsers are tried in registration order because INI command syntax can overlap.
bool ParseScriptCommand(const IniCommandLine &line, std::span<const CommandParser> parsers);

}
