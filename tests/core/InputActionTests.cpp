#include "../../Core/Input/InputActions.h"
#include "../support/RuntimeBackendStubs.h"

#include <cassert>
#include <memory>
#include <vector>

using namespace xxmi;

namespace {

class FakeButton : public InputButton {
public:
	bool *state;

	explicit FakeButton(bool *state) : state(state) {}

	bool CheckState() override { return *state; }
};

class CountingListener : public InputListener {
public:
	int downs = 0;
	int ups = 0;

	void DownEvent() override { downs++; }
	void UpEvent() override { ups++; }
};

void a_plain_action_fires_once_per_edge()
{
	bool key = false;
	const auto listener = std::make_shared<CountingListener>();
	InputAction action(new FakeButton(&key), listener);

	assert(!action.Dispatch());

	key = true;
	assert(action.Dispatch());
	assert(!action.Dispatch());
	assert(listener->downs == 1 && listener->ups == 0);

	key = false;
	assert(action.Dispatch());
	assert(!action.Dispatch());
	assert(listener->downs == 1 && listener->ups == 1);
}

void a_repeating_action_repeats_only_while_down_and_at_the_rate()
{
	bool key = false;
	const auto listener = std::make_shared<CountingListener>();

	// 4 per second: one every 250 ms.
	RepeatingInputAction action(new FakeButton(&key), listener, 4);

	test::SetMonotonicMs(10000);
	key = true;
	assert(action.Dispatch());
	assert(listener->downs == 1);

	test::SetMonotonicMs(10100);
	assert(!action.Dispatch());

	test::SetMonotonicMs(10250);
	assert(action.Dispatch());
	assert(listener->downs == 2);

	// The release is also held back until the interval has passed:
	key = false;
	test::SetMonotonicMs(10300);
	assert(!action.Dispatch());
	assert(listener->ups == 0);

	test::SetMonotonicMs(10500);
	assert(action.Dispatch());
	assert(listener->ups == 1);

	// An idle key neither repeats nor releases again:
	test::SetMonotonicMs(11000);
	assert(!action.Dispatch());
	assert(listener->downs == 2 && listener->ups == 1);
}

void a_delayed_action_fires_after_the_key_has_been_stable_long_enough()
{
	bool key = false;
	const auto listener = std::make_shared<CountingListener>();
	DelayedInputAction action(new FakeButton(&key), listener, 100, 50);

	test::SetMonotonicMs(5000);
	assert(!action.Dispatch());

	key = true;
	assert(!action.Dispatch());

	test::SetMonotonicMs(5099);
	assert(!action.Dispatch());
	assert(listener->downs == 0);

	test::SetMonotonicMs(5100);
	assert(action.Dispatch());
	assert(listener->downs == 1);
	assert(!action.Dispatch());

	key = false;
	test::SetMonotonicMs(5200);
	assert(!action.Dispatch());

	test::SetMonotonicMs(5250);
	assert(action.Dispatch());
	assert(listener->ups == 1);
}

void a_bounce_shorter_than_the_delay_never_fires()
{
	bool key = false;
	const auto listener = std::make_shared<CountingListener>();
	DelayedInputAction action(new FakeButton(&key), listener, 100, 0);

	test::SetMonotonicMs(5000);
	key = true;
	action.Dispatch();

	test::SetMonotonicMs(5060);
	key = false;
	action.Dispatch();

	// The delay restarts from the new press:
	test::SetMonotonicMs(5070);
	key = true;
	action.Dispatch();
	test::SetMonotonicMs(5150);
	assert(!action.Dispatch());

	test::SetMonotonicMs(5170);
	assert(action.Dispatch());
	assert(listener->downs == 1);
}

void the_disable_scope_silences_actions_by_their_scope()
{
	bool key = true;
	bool mod_key = true;
	const auto mod_listener = std::make_shared<CountingListener>();
	const auto user_listener = std::make_shared<CountingListener>();
	const auto always_listener = std::make_shared<CountingListener>();

	InputAction *mod_action = new InputAction(new FakeButton(&mod_key), mod_listener);
	mod_action->disable_scope = InputDisableScope::MODS;
	InputAction *user_action = new InputAction(new FakeButton(&key), user_listener);
	user_action->disable_scope = InputDisableScope::ALL;
	InputAction *always_action = new InputAction(new FakeButton(&key), always_listener);

	AddInputAction(mod_action);
	AddInputAction(user_action);
	AddInputAction(always_action);

	// Mods disabled: the mod binding is silent, the others still fire:
	assert(DispatchInputActions(true, InputDisableScope::MODS));
	assert(mod_listener->downs == 0);
	assert(user_listener->downs == 1);
	assert(always_listener->downs == 1);

	// Everything disabled: only an action without a scope still runs.
	// A scope-ALL action survives a MODS-only disable above, not this one:
	key = false;
	assert(DispatchInputActions(true, InputDisableScope::ALL));
	assert(user_listener->ups == 0);
	assert(always_listener->ups == 1);
	assert(mod_listener->downs == 0);

	ClearInputActions();
	assert(!DispatchInputActions(false, InputDisableScope::NONE));
}

}

int main()
{
	a_plain_action_fires_once_per_edge();
	a_repeating_action_repeats_only_while_down_and_at_the_rate();
	a_delayed_action_fires_after_the_key_has_been_stable_long_enough();
	a_bounce_shorter_than_the_delay_never_fires();
	the_disable_scope_silences_actions_by_their_scope();
}
