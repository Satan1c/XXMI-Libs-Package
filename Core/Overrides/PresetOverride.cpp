#include "PresetOverride.h"

namespace xxmi {

PresetOverrideMap presetOverrides;

void PresetOverride::Trigger(ScriptCommand *triggered_from)
{
	if (unique_triggers_required) {
		triggers_this_frame.insert(triggered_from);
		if (triggers_this_frame.size() >= unique_triggers_required)
			triggered = true;
	} else {
		triggered = true;
	}
}

void PresetOverride::Exclude()
{
	excluded = true;
}

// Called on present to update the activation status.
// If the preset was triggered this frame it will remain active,
// otherwise it will deactivate.
void PresetOverride::Update()
{
	if (!active && triggered && !excluded)
		Override::Activate(true);
	else if (active && (!triggered || excluded))
		Override::Deactivate();

	if (unique_triggers_required)
		triggers_this_frame.clear();
	triggered = false;
	excluded = false;
}

}
