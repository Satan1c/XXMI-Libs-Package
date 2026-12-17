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
	{.name = L"activate", .val = KeyOverrideType::ACTIVATE},
	{.name = L"hold", .val = KeyOverrideType::HOLD},
	{.name = L"toggle", .val = KeyOverrideType::TOGGLE},
	{.name = L"cycle", .val = KeyOverrideType::CYCLE},
	{.name = nullptr, .val = KeyOverrideType::INVALID} // End of list marker
};

enum class TransitionType {
	INVALID = -1,
	LINEAR,
	COSINE,
};
static constexpr EnumName_t<const char *, TransitionType> TransitionTypeNames[] = {
	{.name = "linear", .val = TransitionType::LINEAR},
	{.name = "cosine", .val = TransitionType::COSINE},
	{.name = nullptr, .val = TransitionType::INVALID} // End of list marker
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
