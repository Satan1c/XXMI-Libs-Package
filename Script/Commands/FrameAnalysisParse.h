#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

// "analyse_options = dump_rt jps": every unknown word is warned about, and the command is still accepted.
bool ParseFrameAnalysisOptionsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

// "dump = [options] target"; false when no word is left for the target, or it does not parse or names a whole pool.
bool ParseFrameAnalysisDumpCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}
