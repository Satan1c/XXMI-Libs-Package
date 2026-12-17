#pragma once

#include "IniDocument.h"
#include "../../Core/Overrides/ShaderOverride.h"

namespace xxmi {

using ShaderOverrideCompile = void (*)(const wchar_t *id, ScriptProgram *pre, ScriptProgram *post,
		const wchar_t *keys[]);
using ShaderOverrideCompileLine = void (*)(const wchar_t *id, const wchar_t *key, const wchar_t *value,
		ScriptProgram *program, const std::wstring *ini_namespace);
using IniSectionLog = void (*)(const std::wstring &message);

// The backend supplies command compilation and owns the lock protecting the override map.
void ParseShaderOverrideSections(IniSections &ini_sections, ShaderOverrideMap &overrides,
		ShaderOverrideCompile compile, ShaderOverrideCompileLine compile_line,
		IniSectionLog log_info, IniSectionLog warn, IniSectionLog notice);

}
