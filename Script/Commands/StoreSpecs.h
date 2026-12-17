#pragma once

#include <memory>
#include <optional>
#include <string>

#include "../../Core/Expressions/Expression.h"
#include "../../Core/Variables/ScriptVariable.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// "store = $var, ResourceBuffer, offset": reads one value out of a buffer into a variable or a pool variable.
struct StoreSpec {
	std::wstring section;

	// Exactly one of the two destinations is set:
	ScriptVariable *variable = nullptr;
	std::optional<ParsedResourceTarget> pool_variable;

	ParsedResourceTarget source;
	std::unique_ptr<Expression> offset;
};

}
