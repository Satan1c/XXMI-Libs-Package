#include "Script/Commands/CommandRegistry.h"

#include <algorithm>

namespace xxmi {

bool ParseScriptCommand(const IniCommandLine &line, const std::span<const CommandParser> parsers)
{
	return std::ranges::any_of(parsers, [&](const auto parse) { return parse(line); });
}

}
