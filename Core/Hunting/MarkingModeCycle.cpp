#include "MarkingModeCycle.h"

#include "HuntingGate.h"
#include "../State/CoreState.h"

namespace xxmi::hunting {

void NextMarkingMode(void *)
{
	HuntingState &hunting = core_state().hunting;

	if (!HuntingEnabled(hunting))
		return;

	hunting.marking_mode = static_cast<MarkingMode>(static_cast<int>(hunting.marking_mode) + 1);

	if (hunting.marking_mode >= MarkingMode::INVALID)
		hunting.marking_mode = MarkingMode::SKIP;
}

}
