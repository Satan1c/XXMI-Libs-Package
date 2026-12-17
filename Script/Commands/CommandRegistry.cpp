#include "CommandRegistry.h"

namespace xxmi {

bool ParseScriptCommand(const IniCommandLine &line, const std::span<const CommandParser> parsers)
{
	for (const auto parse : parsers) {
		if (parse(line))
			return true;
	}

	return false;
}

}
