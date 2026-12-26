#pragma once

#include <cstdint>
#include "Common/EnumName.h"
#include <memory>

namespace xxmi {

// A source of key state, such as one polled keyboard key or controller button.
class InputButton {
public:
	virtual ~InputButton() = default;

	virtual bool CheckState() = 0;
};

}

namespace xxmi {

// For cases where implementing InputListener is overkill
// (when a key binding's handler needs no instance specific information),
// a callback function may be used with this type signature.
// A callback that needs a graphics device reaches it through its backend,
// like the listeners do.
using InputCallback = void (*)(void *private_data);

}

namespace xxmi {

enum class InputDisableScope : std::int8_t {
	INVALID = -1,
	NONE    = 0,
	MODS    = 1,
	ALL     = 2,
};

static constexpr EnumName_t<const wchar_t*, InputDisableScope> InputDisableScopeNames[] = {
	{L"mods", InputDisableScope::MODS},
	{L"all", InputDisableScope::ALL},

	{nullptr, InputDisableScope::INVALID} // End of list marker
};

// Every holder of a copy keeps the commands of one owner marked as running.
using CommandRun = std::shared_ptr<void>;

// Receives the key events of an InputAction.
// A listener that needs a graphics device reaches it through its backend:
// the Core input logic carries none.
class InputListener {
public:
	virtual ~InputListener() = default;

	virtual void DownEvent() = 0;
	virtual void UpEvent() {}

	// The listener whose commands the events run: Key and Back of a cycle share those of the cycle.
	virtual InputListener &CommandOwner() { return *this; }

	// The commands of this owner run while anything else holds a copy.
	const CommandRun command_run = std::make_shared<char>();

	// Set once input is dispatched inside the commands of a key while those of this owner run.
	bool nested_dispatch = false;
};

}

namespace xxmi {

// Marks the input dispatched in its lifetime as nested in the commands of a key.
class KeyCommandScope {
public:
	KeyCommandScope();
	~KeyCommandScope();

	KeyCommandScope(const KeyCommandScope &) = delete;
	KeyCommandScope &operator=(const KeyCommandScope &) = delete;
};

}

namespace xxmi {

// Combines an InputButton and an InputListener,
// firing the listener on the edges of the button state.
class InputAction {
public:
	bool last_state;
	InputButton *button;
	std::shared_ptr<InputListener> listener;
	InputDisableScope disable_scope = InputDisableScope::INVALID;

	InputAction(InputButton *button, std::shared_ptr<InputListener> listener);
	virtual ~InputAction();

	virtual bool Dispatch();
};

// Adds auto-repeat to a key binding.
class RepeatingInputAction : public virtual InputAction {
	int repeatRate = 8;			// repeats per second
	std::uint64_t lastTick = 0;

public:
	RepeatingInputAction(InputButton *button, std::shared_ptr<InputListener> listener, int repeat);
	bool Dispatch() override;
};

// Adds delays to the activation of a key binding.
class DelayedInputAction : public virtual InputAction {
	int delay_down, delay_up;
	bool effective_state;
	std::uint64_t state_change_time;
public:
	DelayedInputAction(InputButton *button, std::shared_ptr<InputListener> listener, int delay_down, int delay_up);
	bool Dispatch() override;
};

}

namespace xxmi {

// Takes ownership of the action.
void AddInputAction(InputAction *action);

// Not safe to call from within a listener: the dispatch loop is iterating the actions.
void ClearInputActions();

// Polls every action that the disable scope does not silence;
// true when any of them fired an event.
bool DispatchInputActions(bool disable_input, InputDisableScope disable_scope);

}
