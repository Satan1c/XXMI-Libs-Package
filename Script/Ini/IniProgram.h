#pragma once

#include <functional>
#include <string_view>

#include "IniDocument.h"
#include "../Commands/CommandRegistry.h"

namespace xxmi {

using IniProgramParser = std::function<bool(const IniCommandLine &)>;
using IniProgramWarning = void (*)(const std::wstring &);

// Compiles ordered INI lines into phase-specific programs with a shared local scope.
void CompileIniProgram(const wchar_t *section, IniSectionVector &lines, ScriptProgram &pre,
		ScriptProgram *post, const wchar_t *const *whitelist, std::wstring_view user_namespace,
		const IniProgramParser &parse, IniProgramWarning warn);

}
