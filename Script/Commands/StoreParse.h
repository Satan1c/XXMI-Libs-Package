#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "store = $var, source, offset"; false when the arguments do not parse, with the syntax error already reported.
bool ParseStoreCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}
