#pragma once

#include <map>

#include "../../Graphics/Common/EnumName.h"
#include "../IniParam.h"
#include "../Runtime/RuntimeBackend.h"
#include "../Variables/ScriptVariable.h"

namespace xxmi {

enum class KeyOverrideType {
	INVALID = -1,
	ACTIVATE,
	HOLD,
	TOGGLE,
	CYCLE,
};
static constexpr EnumName_t<const wchar_t *, KeyOverrideType> KeyOverrideTypeNames[] = {
	{L"activate", KeyOverrideType::ACTIVATE},
	{L"hold", KeyOverrideType::HOLD},
	{L"toggle", KeyOverrideType::TOGGLE},
	{L"cycle", KeyOverrideType::CYCLE},
	{nullptr, KeyOverrideType::INVALID} // End of list marker
};

enum class TransitionType {
	INVALID = -1,
	LINEAR,
	COSINE,
};
static constexpr EnumName_t<const char *, TransitionType> TransitionTypeNames[] = {
	{"linear", TransitionType::LINEAR},
	{"cosine", TransitionType::COSINE},
	{nullptr, TransitionType::INVALID} // End of list marker
};

// The flat slot is idx*4 + component,
// matching the XMFLOAT4 ordering of the backend's ini param storage.
using OverrideParam = core::IniParamRef;

inline float &ini_param_value(const OverrideParam &param)
{
	return *IniParamSlot(param.slot());
}

typedef std::map<OverrideParam, float> OverrideParams;
typedef std::map<ScriptVariable*, float> OverrideVars;

}
