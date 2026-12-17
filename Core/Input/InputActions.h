#pragma once

#include "InputAction.h"

namespace xxmi {

// Takes ownership of the action.
void AddInputAction(InputAction *action);

// Not safe to call from within a listener: the dispatch loop is iterating the actions.
void ClearInputActions();

// Polls every action that the disable scope does not silence;
// true when any of them fired an event.
bool DispatchInputActions(bool disable_input, InputDisableScope disable_scope);

}
