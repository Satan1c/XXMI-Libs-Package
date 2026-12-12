#pragma once

#include <cstdint>
#include <memory>

#include "InputButton.h"
#include "InputListener.h"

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
private:
	int repeatRate = 8;			// repeats per second
	std::uint64_t lastTick = 0;

public:
	RepeatingInputAction(InputButton *button, std::shared_ptr<InputListener> listener, int repeat);
	bool Dispatch() override;
};

// Adds delays to the activation of a key binding.
class DelayedInputAction : public virtual InputAction {
private:
	int delay_down, delay_up;
	bool effective_state;
	std::uint64_t state_change_time;
public:
	DelayedInputAction(InputButton *button, std::shared_ptr<InputListener> listener, int delayDown, int delayUp);
	bool Dispatch() override;
};

}
