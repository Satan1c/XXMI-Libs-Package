#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// The lines whose whole meaning is a fixed word:
// "handling = skip" or "= abort", "special = draw_3dmigoto_overlay",
// and "<any key> = snapshotinitialtextures" or "= restoreinitialtextures".
// False when the line is none of them, so the other parsers can have it.
bool ParseFixedKeywordCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}
