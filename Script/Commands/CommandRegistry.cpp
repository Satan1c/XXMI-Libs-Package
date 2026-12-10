#include "CommandRegistry.h"

namespace xxmi {

bool ParseScriptCommand(const IniCommandLine &line, std::span<const CommandParser> parsers)
{
	for (auto parse : parsers) {
		if (parse(line))
			return true;
	}

	return false;
}

}
