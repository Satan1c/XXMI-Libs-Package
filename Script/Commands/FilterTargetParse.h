#pragma once

#include <string>

#include "FilterTargetSpec.h"
#include "ParseEnvironment.h"

namespace xxmi {

// Fills out as it recognises the text, so a failed parse leaves what it got through.
// "null" is a target only as a source; false when the text is not a filter or a member suffix is malformed.
bool ParseFilterTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, ParsedFilterTarget *out);

}
