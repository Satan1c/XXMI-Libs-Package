#pragma once

#include <string>
#include <utility>

#include "../../Graphics/Common/util_min.h"

namespace xxmi {

enum class VariableFlags {
	NONE            = 0,
	GLOBAL          = 0x00000001,
	PERSIST         = 0x00000002,
	LOCKED          = 0x00000004,
	INVALID         = static_cast<signed>(0xffffffff),
};
SENSIBLE_ENUM(VariableFlags);
class ScriptVariable {
public:
	std::wstring name;
	// TODO: Additional types, such as hash
	float fval;
	VariableFlags flags;

	ScriptVariable(std::wstring name, const float fval, const VariableFlags flags) :
		name(std::move(name)), fval(fval), flags(flags)
	{}

	void CopyStateFrom(const ScriptVariable &src);
};

}
