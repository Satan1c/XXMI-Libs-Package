#pragma once

#include <string>

#include "../../Core/Runtime/ScriptProgram.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"

namespace xxmi {

// A line whose key is a resource target: "vb0->ElementFormat(...) = ...", "$PoolFoo[0] = ...", "ps-t0 = ref ResourceFoo".
// The key decides which parser builds the command; false when the key is not a target or that parser rejects the line.
bool ParseResourceCopyTargetDirective(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory);

// "FilterFoo = ref FilterBar"; false when the key is not a filter or the line is rejected.
bool ParseResourceFilterTargetDirective(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory);

}
