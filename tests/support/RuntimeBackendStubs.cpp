// Host-test definitions of the backend seam in Core/Runtime/RuntimeBackend.h.

#include "../../Core/Runtime/RuntimeBackend.h"
#include "../../Core/Runtime/ScriptRuntime.h"
#include "../../Core/State/CoreState.h"

#include <array>

CoreState &core_state()
{
	static CoreState state;
	return state;
}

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
