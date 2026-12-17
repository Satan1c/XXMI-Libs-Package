#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// Null when the source is neither a pool nor null, a pool cannot be deep copied, or a target names no pool.
std::unique_ptr<ScriptCommand> ParsePoolCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// Null when the pool is unknown (or lost its persistence while loading the user config) or the expression is bad.
std::unique_ptr<ScriptCommand> ParsePoolVariableOperation(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring *ini_namespace, VariableScope *scope,
		ParsedResourceTarget &&dst, ParseEnvironment &environment, CommandFactory &factory);

}
