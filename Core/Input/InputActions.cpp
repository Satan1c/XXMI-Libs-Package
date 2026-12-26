#include "Core/Input/InputActions.h"
#include <utility>
#include "Core/Runtime/ScriptRuntime.h"
#include <vector>

namespace xxmi {

InputAction::InputAction(InputButton *button, std::shared_ptr<InputListener> listener) :
		last_state(false),
		button(button),
		listener(std::move(listener))
	{}

InputAction::~InputAction()
{
	delete button;
}

bool InputAction::Dispatch()
{
	const bool state = button->CheckState();

	if (state == last_state)
		return false;

	if (state)
		listener->DownEvent();
	else
		listener->UpEvent();

	last_state = state;

	return true;
}

RepeatingInputAction::RepeatingInputAction(InputButton *button, std::shared_ptr<InputListener> listener, const int repeat) :
	InputAction(button, std::move(listener)),
	repeatRate(repeat)
{}

bool RepeatingInputAction::Dispatch()
{
	// Dispatch is called far more often than a human can press a key,
	// an artifact of where we get processing time (the game's draw calls).
	// Skip processing against MonotonicMs (GetTickCount64 on Windows):
	// this keeps auto-repeat slow enough to be usable, and consistent.
	const int ms = 1000 / repeatRate;
	if (MonotonicMs() < lastTick + ms)
		return false;

	const bool state = button->CheckState();

	// Only allow auto-repeat for down events.
	if (state || state != last_state)
	{
		if (state)
			listener->DownEvent();
		else
			listener->UpEvent();

		lastTick = MonotonicMs();
		last_state = state;

		return true;
	}

	return false;
}

DelayedInputAction::DelayedInputAction(InputButton *button, std::shared_ptr<InputListener> listener, const int delay_down, const int delay_up) :
	InputAction(button, std::move(listener)),
	delay_down(delay_down),
	delay_up(delay_up),
	effective_state(false),
	state_change_time(0)
{}

bool DelayedInputAction::Dispatch()
{
	const std::uint64_t now = MonotonicMs();
	const bool state = button->CheckState();

	if (state != last_state)
		state_change_time = now;
	last_state = state;

	if (state != effective_state) {
		if (state && now - state_change_time >= static_cast<std::uint64_t>(delay_down)) {
			effective_state = state;
			listener->DownEvent();

			return true;
		}

		if (!state && now - state_change_time >= static_cast<std::uint64_t>(delay_up)) {
			effective_state = state;
			listener->UpEvent();

			return true;
		}
	}

	return false;
}

}

namespace xxmi {

static std::vector<InputAction *> actions;

void AddInputAction(InputAction *action)
{
	actions.push_back(action);
}

void ClearInputActions()
{
	for (const InputAction *const action : actions)
		delete action;

	actions.clear();
}

static int key_command_depth = 0;

KeyCommandScope::KeyCommandScope()
{
	key_command_depth++;
}

KeyCommandScope::~KeyCommandScope()
{
	key_command_depth--;
}

// Commands whose post list still waits hold their keys only after a nested dispatch:
// two keys of one section pressed in the same frame both start them in that frame.
static bool CommandsHoldKeys(InputListener &owner)
{
	const bool running = owner.command_run.use_count() > 1;
	owner.nested_dispatch = running && (owner.nested_dispatch || key_command_depth > 0);

	return owner.nested_dispatch;
}

// A listener can dispatch input again: a long dump does, so that a key can abort it.
// Keys whose own commands still run are left out, or those would run themselves without end.
static bool DispatchOutsideItself(InputAction *action)
{
	InputListener &owner = action->listener->CommandOwner();
	if (CommandsHoldKeys(owner))
		return false;

	const CommandRun run = owner.command_run;
	const KeyCommandScope scope;

	return action->Dispatch();
}

bool DispatchInputActions(const bool disable_input, const InputDisableScope disable_scope)
{
	bool input_processed = false;

	for (InputAction *action : actions) {
		if (disable_input
			&& action->disable_scope >= InputDisableScope::MODS
			&& disable_scope >= action->disable_scope)
			continue;

		input_processed |= DispatchOutsideItself(action);
	}

	return input_processed;
}

}
