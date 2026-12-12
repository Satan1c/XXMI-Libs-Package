#pragma once

// Binds a whole variable pool (`cs-t2 = $PoolFoo`) as a typed R32_FLOAT shader buffer.

#include "CommandList.h"

// Returns null when the line is not a pool binding, so the generic copy parser can have it.
CommandListCommand* ParsePoolVariableBinding(ResourceCopyTarget& dst, const wstring& value, const wstring* ini_namespace);
