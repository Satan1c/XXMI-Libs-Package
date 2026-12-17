#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "CommandFactory.h"
#include "FilterTargetSpec.h"
#include "ParseEnvironment.h"
#include "ResourceCopySpec.h"

namespace xxmi {

// Reads the right-hand side of a filter copy: the source filter and the options around it.
// Unknown options are warned about; false when there is no source or the text is malformed.
bool ParseFilterCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedFilterTarget *src, ResourceCopyOptions *options);

// Null when the destination is not a plain filter, the source is not a plain filter or null,
// or a deep copy is asked for, which filters do not support.
std::unique_ptr<ScriptCommand> ParseFilterCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// "FilterFoo = ref FilterBar": null when the line is not a filter assignment or is rejected.
std::unique_ptr<ScriptCommand> ParseFilterTargetDirective(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory);

}
