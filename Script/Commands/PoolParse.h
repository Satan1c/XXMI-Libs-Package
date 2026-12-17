#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "../Expressions/CompoundAssignment.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// Null when the source is neither a pool nor null, a pool cannot be deep copied, or a target names no pool.
std::unique_ptr<ScriptCommand> ParsePoolCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// Null when the pool is unknown (or lost its persistence while loading the user config) or the expression is bad.
// compound is the "$Pool[0] += 1" the value belongs to, if any.
std::unique_ptr<ScriptCommand> ParsePoolVariableOperation(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring *ini_namespace, VariableScope *scope,
		const CompoundAssignment *compound, ParsedResourceTarget &&dst, ParseEnvironment &environment,
		CommandFactory &factory);

// "$Pool[0] += 1": parses the target the compound names, which must be a single pool variable.
std::unique_ptr<ScriptCommand> ParseCompoundPoolVariable(const wchar_t *section, const CompoundAssignment &compound,
		const std::wstring &rhs, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory);

// Null, with dst untouched, when the line is not a pool binding, so the generic copy parser can have it.
std::unique_ptr<ScriptCommand> ParsePoolVariableBinding(ParsedResourceTarget &dst, const std::wstring &value,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory);

}
