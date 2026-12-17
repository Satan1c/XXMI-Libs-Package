#include "InputActions.h"

#include <vector>

namespace xxmi {

static std::vector<InputAction *> actions;

void AddInputAction(InputAction *action)
{
	actions.push_back(action);
}

void ClearInputActions()
{
	for (InputAction *const action : actions)
		delete action;

	actions.clear();
}

bool DispatchInputActions(const bool disable_input, const InputDisableScope disable_scope)
{
	bool input_processed = false;

	for (InputAction *action : actions) {
		if (disable_input
			&& action->disable_scope >= InputDisableScope::MODS
			&& disable_scope >= action->disable_scope)
			continue;

		input_processed |= action->Dispatch();
	}

	return input_processed;
}

}
