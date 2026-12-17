#include "TuneValues.h"

#include <cstdint>

#include "HuntingGate.h"
#include "../Runtime/RuntimeBackend.h"
#include "../State/CoreState.h"

namespace xxmi::hunting {

namespace {

void Tune(void *private_data, const float direction)
{
	CoreState &state = core_state();
	const std::intptr_t index = reinterpret_cast<std::intptr_t>(private_data);

	if (!HuntingEnabled(state.hunting))
		return;

	state.runtime.gTuneValue[index] += direction * state.runtime.gTuneStep;
	LogInfoMessage("> Value %lld tuned to %f\n", static_cast<long long>(index + 1), state.runtime.gTuneValue[index]);
}

}

void TuneUp(void *private_data)
{
	Tune(private_data, 1.0f);
}

void TuneDown(void *private_data)
{
	Tune(private_data, -1.0f);
}

}
