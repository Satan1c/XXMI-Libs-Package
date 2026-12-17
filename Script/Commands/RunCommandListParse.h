#pragma once

#include <string>

#include "CommandFactory.h"
#include "CommandListInsertion.h"
#include "ParseEnvironment.h"

namespace xxmi {

struct ExplicitCommandListSection;

// The explicit command list a name refers to, spelled in the ini namespace or outside it; null when there is none.
// The name is lowered here because key and preset lines reach the parser as written.
ExplicitCommandListSection *FindExplicitCommandList(ParseEnvironment &environment, const std::wstring &name,
		const std::wstring *ini_namespace);

// "run = CommandListFoo" or "run = BuiltInCommandListFoo"; false when no such command list exists.
bool ParseRunCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment);

// "CommandListFoo = [options] CommandListBar" or "= null"; false when a list is unknown
// or the destination holds commands of another namespace.
bool ParseCopyCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}
