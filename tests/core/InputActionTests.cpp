#include "Core/Input/InputActions.h"
#include "tests/support/FakeButton.h"
#include "tests/support/RuntimeBackendStubs.h"

#include <cassert>
#include <functional>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace xxmi;
using test::FakeButton;

namespace {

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

// Dispatches input from its own events, like a key whose command list dumps a buffer.
class NestingListener : public CountingListener {
public:
	std::function<void()> before_nested;

	void DownEvent() override
	{
		CountingListener::DownEvent();
		Nest();
	}

	void UpEvent() override
	{
		CountingListener::UpEvent();
		Nest();
	}

private:
	bool nesting = false;

	void Nest()
	{
		assert(!nesting);
		nesting = true;

		if (before_nested)
			before_nested();

		DispatchInputActions(false, InputDisableScope::NONE);
		nesting = false;
	}
};

void a_plain_action_does_not_run_inside_its_own_listener()
{
	bool key = false;
	bool other_key = false;
	const auto listener = std::make_shared<NestingListener>();
	const auto other_listener = std::make_shared<CountingListener>();

	AddInputAction(new InputAction(new FakeButton(&key), listener));
	AddInputAction(new InputAction(new FakeButton(&other_key), other_listener));

	// Another key pressed while the listener runs still fires, once:
	listener->before_nested = [&] { other_key = true; };
	key = true;
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && other_listener->downs == 1);

	assert(!DispatchInputActions(false, InputDisableScope::NONE));

	key = false;
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && listener->ups == 1);

	ClearInputActions();
}

void two_keys_of_one_listener_do_not_run_inside_each_other()
{
	bool first_key = true;
	bool second_key = false;
	const auto listener = std::make_shared<NestingListener>();

	AddInputAction(new InputAction(new FakeButton(&first_key), listener));
	AddInputAction(new InputAction(new FakeButton(&second_key), listener));

	listener->before_nested = [&] { second_key = true; };
	assert(DispatchInputActions(false, InputDisableScope::NONE));

	// The second key still fires, after the listener has returned:
	assert(listener->downs == 2);

	ClearInputActions();
}

void a_release_during_the_listener_fires_after_it()
{
	bool key = true;
	const auto listener = std::make_shared<NestingListener>();
	AddInputAction(new InputAction(new FakeButton(&key), listener));

	listener->before_nested = [&] { key = false; };
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && listener->ups == 0);

	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && listener->ups == 1);

	ClearInputActions();
}

class ThrowingListener : public CountingListener {
public:
	void DownEvent() override
	{
		CountingListener::DownEvent();
		throw std::runtime_error("The commands failed");
	}
};

bool dispatch_throws()
{
	try {
		DispatchInputActions(false, InputDisableScope::NONE);
	} catch (const std::runtime_error &) {
		return true;
	}

	return false;
}

void an_exception_in_a_listener_does_not_disable_its_key()
{
	bool key = true;
	const auto listener = std::make_shared<ThrowingListener>();
	AddInputAction(new InputAction(new FakeButton(&key), listener));

	assert(dispatch_throws());
	assert(dispatch_throws());
	assert(listener->downs == 2);

	ClearInputActions();
}

void a_repeating_action_does_not_repeat_inside_a_listener_longer_than_its_interval()
{
	bool key = true;
	const auto listener = std::make_shared<NestingListener>();
	AddInputAction(new RepeatingInputAction(new FakeButton(&key), listener, 4));

	test::SetMonotonicMs(20000);
	listener->before_nested = [] { test::SetMonotonicMs(21000); };
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1);

	// The interval counts from the end of the listener:
	assert(!DispatchInputActions(false, InputDisableScope::NONE));

	test::SetMonotonicMs(21250);
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 2);

	ClearInputActions();
}

void a_delayed_action_does_not_run_inside_its_own_listener()
{
	bool key = true;
	const auto listener = std::make_shared<NestingListener>();
	AddInputAction(new DelayedInputAction(new FakeButton(&key), listener, 100, 0));

	test::SetMonotonicMs(30000);
	assert(!DispatchInputActions(false, InputDisableScope::NONE));

	test::SetMonotonicMs(30100);
	listener->before_nested = [&] { key = false; };
	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && listener->ups == 0);

	assert(DispatchInputActions(false, InputDisableScope::NONE));
	assert(listener->downs == 1 && listener->ups == 1);

	ClearInputActions();
}

void the_disable_scope_silences_actions_by_their_scope()
{
	bool key = true;
	bool mod_key = true;
	const auto mod_listener = std::make_shared<CountingListener>();
	const auto user_listener = std::make_shared<CountingListener>();
	const auto always_listener = std::make_shared<CountingListener>();

	auto *mod_action = new InputAction(new FakeButton(&mod_key), mod_listener);
	mod_action->disable_scope = InputDisableScope::MODS;
	auto *user_action = new InputAction(new FakeButton(&key), user_listener);
	user_action->disable_scope = InputDisableScope::ALL;
	auto *always_action = new InputAction(new FakeButton(&key), always_listener);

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
	a_plain_action_does_not_run_inside_its_own_listener();
	two_keys_of_one_listener_do_not_run_inside_each_other();
	a_release_during_the_listener_fires_after_it();
	an_exception_in_a_listener_does_not_disable_its_key();
	a_repeating_action_does_not_repeat_inside_a_listener_longer_than_its_interval();
	a_delayed_action_does_not_run_inside_its_own_listener();
	the_disable_scope_silences_actions_by_their_scope();
}
