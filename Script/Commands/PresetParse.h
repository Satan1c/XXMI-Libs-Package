#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "preset = PresetFoo" or "exclude_preset = PresetFoo", with or without the "preset" prefix on the name;
// false when no such preset exists.
bool ParsePresetCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, bool exclude, ParseEnvironment &environment, CommandFactory &factory);

}
