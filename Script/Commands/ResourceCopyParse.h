#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"
#include "ResourceCopySpec.h"

namespace xxmi {

// Reads the right-hand side of a resource copy: the source target and the options around it.
// Unknown options are warned about; false when there is no source or the text is malformed.
bool ParseResourceCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedResourceTarget *src, ResourceCopyOptions *options);

// Settles the options the ini left out and makes a referenced source carry the flags its destination needs;
// null when the flags are incompatible or a target names no resource.
std::unique_ptr<ScriptCommand> ParseResourceCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

}
