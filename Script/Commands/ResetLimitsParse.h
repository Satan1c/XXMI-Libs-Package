#pragma once

#include <string>

#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "reset_per_frame_limits = ResourceFoo" or "= CustomShaderFoo"; any other value resets nothing but is still accepted.
// False when the named resource or shader does not exist.
bool ParseResetPerFrameLimitsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment);

}
