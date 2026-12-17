#include "HuntingToggles.h"

#include "HuntingGate.h"
#include "../Runtime/RuntimeBackend.h"
#include "../State/CoreState.h"

namespace xxmi::hunting {

void ToggleHunting(void *)
{
	HuntingState &hunting = core_state().hunting;

	if (hunting.hunting == HUNTING_MODE_ENABLED)
		hunting.hunting = HUNTING_MODE_SOFT_DISABLED;
	else
		hunting.hunting = HUNTING_MODE_ENABLED;

	LogInfoMessage("> Hunting toggled to %d\n", hunting.hunting);
}

void DisableFix(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("show_original pressed - switching to original shaders\n");
	state.hunting.fix_enabled = false;
}

void EnableFix(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("show_original released - switching to replaced shaders\n");
	state.hunting.fix_enabled = true;
}

void DisableDeferred(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("Disabling execution of deferred command lists\n");
	state.resources.deferred_contexts_enabled = false;
}

void EnableDeferred(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("Enabling execution of deferred command lists\n");
	state.resources.deferred_contexts_enabled = true;
}

}
