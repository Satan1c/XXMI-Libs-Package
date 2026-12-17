#pragma once

#include <string>

#include "../../Core/Runtime/ScriptProgram.h"
#include "ParseEnvironment.h"

namespace xxmi {

// The value as the analyse_frame log prints it.
std::wstring FormatLogFloat(float value);

// Parse IniParams overrides, in forms such as
// x = 0.3 (set parameter to specific value, e.g. for shader partner filtering)
// y2 = ps-t0 (use parameter for texture filtering based on texture slot of shader type)
// z3 = rt_width / rt_height (set parameter to render target width/height)
// w4 = res_width / res_height (set parameter to resolution width/height)
bool ParseIniParamOverride(const wchar_t *section, const wchar_t *key, std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment);

// "$x = ..." and "local $x = ...", or a bare "local $x" declaration when raw_line holds it.
bool ParseVariableAssignment(const wchar_t *section, const wchar_t *key, std::wstring *val, const std::wstring *raw_line,
		ScriptProgram *command_list, ScriptProgram *pre_command_list, const std::wstring *ini_namespace,
		ParseEnvironment &environment);

}
