#pragma once

#include "../../Core/Variables/ScriptVariable.h"

namespace xxmi {

using IniFloatInitializer = bool (*)(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, float &out, bool warn, const std::wstring *ini_namespace);

// Also used by pool variables, which share the persistent variable registry.
ScriptVariable *RegisterGlobalVariable(const std::wstring &name, float fval, VariableFlags flags);

// Parses global declarations and removes them from the Constants command list.
void ParseConstantsSection(IniFloatInitializer parse_float);

}
