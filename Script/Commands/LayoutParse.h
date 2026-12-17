#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// "vb0->ElementFormat(SEMANTIC, 0) = FORMAT" or "vb0->ElementOffset(SEMANTIC, 0) = 8":
// null when the target is not a plain vertex buffer member,
// or the format, the offset or the semantic name is not valid.
std::unique_ptr<ScriptCommand> ParseLayoutElementOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, const std::wstring &value, ParseEnvironment &environment, CommandFactory &factory);

}
