// Host-test definitions of the backend seam in Core/Runtime/RuntimeBackend.h.

#include "../../Core/Runtime/RuntimeBackend.h"
#include "../../Core/Runtime/ScriptRuntime.h"

#include <array>

namespace xxmi {

ScriptRunObserver *ScriptObserver()
{
	static ScriptRunObserver observer;
	return &observer;
}

float *IniParamSlot(std::size_t slot)
{
	static std::array<float, 64> params{};
	return &params.at(slot);
}

}
