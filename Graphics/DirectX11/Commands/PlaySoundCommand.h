#pragma once

// play = SoundFoo, or play = SoundFoo, <expression> to begin that many milliseconds in.

#include "CommandList.h"

// Returns null when the line does not parse, after saying why.
CommandListCommand* ParsePlaySound(const wchar_t *section, const wchar_t *key, wstring *val,
		const wstring *ini_namespace, CommandListScope *scope);
