#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "if <expr>", "elif <expr>", "else if <expr>", "else" and "endif", the line as written;
// false when the line is none of them or does not parse.
bool ParseFlowControlCommand(const wchar_t *section, const std::wstring &line, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}
