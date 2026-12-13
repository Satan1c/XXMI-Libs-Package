#pragma once

// stop = SoundFoo

#include "CommandList.h"

// Returns null when the sound is unknown, after saying so.
CommandListCommand* ParseStopSound(const wchar_t *section, const wchar_t *key, wstring *val,
		const wstring *ini_namespace);
