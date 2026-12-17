#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// The draw and dispatch keys ("draw", "drawindexed", "dispatchindirect", ...); false when the key is none of them
// or the arguments do not parse, which is the last thing the general command parser tries.
bool ParseDrawCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}
