#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "play = SoundFoo[, <start ms>]"; false when the sound is unknown or the line does not parse.
bool ParsePlaySoundCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

// "stop = SoundFoo"; false when the sound is unknown.
bool ParseStopSoundCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}
