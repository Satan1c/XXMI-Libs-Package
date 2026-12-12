// Host-test definitions of the backend seam in Core/Runtime/RuntimeBackend.h.

#include "RuntimeBackendStubs.h"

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

static std::uint64_t monotonic_ms = 0;

std::uint64_t MonotonicMs()
{
	return monotonic_ms;
}

namespace test {

void SetMonotonicMs(std::uint64_t now_ms)
{
	monotonic_ms = now_ms;
}

}

}
