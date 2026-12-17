#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "CommandFactory.h"
#include "ParseEnvironment.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// "ps-t[FilterFoo] = ref ResourceBar": null when the slot is not a ps-t one or a referenced resource cannot be bound there.
std::unique_ptr<ScriptCommand> ParseSlotFilterOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// Binding "ps-t[$a:$b] = ref PoolFoo[$c:$d]" or fetching "PoolFoo[$c:$d] = ref ps-t[$a:$b]";
// null, with a warning, when the other side does not fit or the flags are incompatible.
std::unique_ptr<ScriptCommand> ParseSlotRangeOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// "PoolFoo[$a:$b] = ref PoolBar[$c:$d]": null, with a warning, when only one side is a pool range or the flags are incompatible.
std::unique_ptr<ScriptCommand> ParsePoolRangeOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

}
