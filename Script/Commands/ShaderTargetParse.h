#pragma once

#include <string>

#include "ParseEnvironment.h"
#include "ShaderTargetSpec.h"

namespace xxmi {

// A pipeline stage ("vs", "hs", "ds", "gs", "ps", "cs") with an optional "->member" suffix.
// Fills out as it recognises the text, so a failed parse leaves what it got through.
bool ParseShaderTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedShaderTarget *out);

}
