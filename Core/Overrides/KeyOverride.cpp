#include "KeyOverride.h"

namespace xxmi {

void KeyOverride::DownEvent()
{
	if (type == KeyOverrideType::TOGGLE)
		return Toggle();

	if (type == KeyOverrideType::HOLD && !active)
		return Activate(true);

	return Activate(false);
}

void KeyOverride::UpEvent()
{
	if (type == KeyOverrideType::HOLD)
		return Deactivate();
}

void KeyOverrideCycle::AddPreset(const KeyOverride &preset)
{
	presets.push_back(preset);
}

void KeyOverrideCycle::UpdateCurrent()
{
	// If everything in the current preset matches reality,
	// or the current transition target, we are good:
	if (current >= 0 && static_cast<size_t>(current) < presets.size() && presets[current].MatchesCurrent())
		return;

	// The current preset doesn't match reality - we've got out of sync.
	// Search for any other presets that do match:
	for (unsigned i = 0; i < presets.size(); i++) {
		if (static_cast<int>(i) != current && presets[i].MatchesCurrent()) {
			LogInfoMessage("Resynced key cycle: %i -> %i\n", current, i);
			current = static_cast<int>(i);
			return;
		}
	}
}

void KeyOverrideCycle::DownEvent()
{
	if (presets.empty())
		return;

	if (smart)
		UpdateCurrent();

	if (current == -1)
		current = 0;
	else if (wrap)
		current = static_cast<int>((current + 1) % presets.size());
	else if (static_cast<unsigned>(current) < presets.size() - 1)
		current++;
	else
		return;

	presets[current].Activate(false);
}

void KeyOverrideCycle::BackEvent()
{
	if (presets.empty())
		return;

	if (smart)
		UpdateCurrent();

	if (current == -1)
		current = static_cast<int>(presets.size()) - 1;
	else if (wrap)
		current = static_cast<int>(current ? current : presets.size()) - 1;
	else if (current > 0)
		current--;
	else
		return;

	presets[current].Activate(false);
}

void KeyOverrideCycleBack::DownEvent()
{
	return cycle->BackEvent();
}

}
