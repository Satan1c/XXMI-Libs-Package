#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "checktextureoverride = target"; false when the target does not parse or names a whole pool.
bool ParseCheckTextureOverrideCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}
