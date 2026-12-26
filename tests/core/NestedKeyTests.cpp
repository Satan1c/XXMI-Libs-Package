// Keys whose command lists dispatch input again, as a Dump does so that a key can abort it.

#include "Core/Input/InputActions.h"
#include "Core/Overrides/Overrides.h"
#include "tests/support/FakeButton.h"
#include "tests/support/RuntimeBackendStubs.h"

#include <cassert>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace xxmi;

namespace {

const OverrideParam kX(0, core::IniParamComponent::Type::X);

float param()
{
	return *IniParamSlot(kX.slot());
}

// The actions, overrides and transitions are process-wide, as in the DLL.
void reset_world()
{
	ClearInputActions();
	OverrideSave.Reset();
	pending_post_command_lists.clear();
	test::ResetOverrideStubs();
	*IniParamSlot(kX.slot()) = 0;
}

KeyOverride make_key(const KeyOverrideType type, const float target)
{
	OverrideParams params{{kX, target}};
	OverrideVars vars;

	return {type, &params, &vars, 0, 0,
			TransitionType::LINEAR, TransitionType::LINEAR, false, nullptr,
			ScriptProgram(), ScriptProgram()};
}

void bind(bool &key, const std::shared_ptr<InputListener> &listener)
{
	AddInputAction(new InputAction(new test::FakeButton(&key), listener));
}

void dispatch()
{
	DispatchInputActions(false, InputDisableScope::NONE);
}

// The order the swap chain runs them on present:
void present()
{
	dispatch();
	CurrentTransition.UpdateTransitions();
}

std::size_t runs()
{
	return test::OverrideProgramRuns().size();
}

// Whether the runs so far were pre (false) and post (true) lists in this order.
bool ran(const std::vector<bool> &expected)
{
	std::vector<bool> posts;
	for (const test::OverrideProgramRun &run : test::OverrideProgramRuns())
		posts.push_back(run.post);

	return posts == expected;
}

// Runs the action inside the first command list that starts.
void nest_once(const std::function<void()> &action)
{
	test::SetOverrideProgramHook([action, done = false](const test::OverrideProgramRun &) mutable {
		if (std::exchange(done, true))
			return;

		action();
	});
}

// One [Key] section with two keys.
struct TwoKeySection {
	bool first_key = false;
	bool second_key = false;
	std::shared_ptr<KeyOverride> section;

	explicit TwoKeySection(const KeyOverrideType type = KeyOverrideType::ACTIVATE) :
		section(std::make_shared<KeyOverride>(make_key(type, 10)))
	{
		bind(first_key, section);
		bind(second_key, section);
	}
};

void key_and_back_of_a_cycle_do_not_run_inside_each_other()
{
	reset_world();
	bool key = true;
	bool back = false;

	const auto cycle = std::make_shared<KeyOverrideCycle>();
	for (const float value : {10.0f, 20.0f, 30.0f})
		cycle->AddPreset(make_key(KeyOverrideType::CYCLE, value));

	bind(key, cycle);
	bind(back, std::make_shared<KeyOverrideCycleBack>(cycle));

	test::SetOverrideProgramHook([&](const test::OverrideProgramRun &run) {
		if (run.post)
			return;

		const std::size_t runs_before = runs();
		back = true;
		dispatch();
		assert(runs() == runs_before);
	});

	present();
	present();

	// Back still steps, from the first value to the last:
	assert(param() == 30);
	assert(runs() == 4);
}

void a_key_pressed_in_a_post_list_gets_its_own_post_list()
{
	reset_world();
	bool first_key = true;
	bool second_key = true;
	bool third_key = false;

	const auto third = std::make_shared<KeyOverride>(make_key(KeyOverrideType::ACTIVATE, 30));
	bind(first_key, std::make_shared<KeyOverride>(make_key(KeyOverrideType::ACTIVATE, 10)));
	bind(second_key, std::make_shared<KeyOverride>(make_key(KeyOverrideType::ACTIVATE, 20)));
	bind(third_key, third);

	int third_post_runs = 0;
	test::SetOverrideProgramHook([&](const test::OverrideProgramRun &run) {
		if (!run.post)
			return;

		third_key = true;
		dispatch();

		if (run.program != &third->deactivate_command_list)
			return;

		// It sees the value its key has set:
		assert(param() == 30);
		third_post_runs++;
	});

	present();
	assert(third_post_runs == 1);
	assert(runs() == 6);

	// Nothing waits for the next frame: a config reload in between would free the key.
	assert(pending_post_command_lists.empty());
}

void a_key_pressed_again_in_its_post_list_starts_after_it()
{
	reset_world();
	bool key = true;
	bind(key, std::make_shared<KeyOverride>(make_key(KeyOverrideType::ACTIVATE, 10)));

	dispatch();
	nest_once([&] {
		key = false;
		dispatch();
		key = true;
		dispatch();
		key = false;
	});
	CurrentTransition.UpdateTransitions();
	assert(ran({false, true}));

	// The release was not seen during the post list, so it takes effect now, and the next press counts:
	present();
	key = true;
	present();
	assert(ran({false, true, false, true}));
}

void a_second_key_pressed_during_the_commands_waits_for_the_post_list()
{
	reset_world();
	TwoKeySection keys;
	keys.first_key = true;

	nest_once([&] {
		keys.second_key = true;
		dispatch();
	});
	present();
	assert(ran({false, true}));

	present();
	assert(ran({false, true, false, true}));
}

void a_waiting_post_list_holds_its_keys_while_another_key_runs()
{
	reset_world();
	TwoKeySection keys;
	bool other_key = true;
	bind(other_key, std::make_shared<KeyOverride>(make_key(KeyOverrideType::HOLD, 20)));

	keys.first_key = true;
	test::SetOverrideProgramHook([&](const test::OverrideProgramRun &run) {
		if (run.program == &keys.section->activate_command_list)
			return;

		keys.second_key = true;
		dispatch();
	});

	// The pre lists of both keys, then the one post list:
	present();
	assert(ran({false, false, true}));

	present();
	assert(ran({false, false, true, false, true}));
}

void two_keys_pressed_in_one_frame_both_start_in_it()
{
	reset_world();
	TwoKeySection keys;
	keys.first_key = true;
	keys.second_key = true;

	present();
	assert(ran({false, false, true, true}));
}

void a_post_list_that_never_runs_releases_its_keys()
{
	reset_world();
	TwoKeySection keys;
	keys.first_key = true;

	nest_once([&] {
		keys.second_key = true;
		dispatch();
	});
	dispatch();
	assert(ran({false}));

	pending_post_command_lists.clear();
	present();
	assert(ran({false, false, true}));
}

void a_post_list_that_throws_releases_its_keys()
{
	reset_world();
	TwoKeySection keys;
	keys.first_key = true;
	dispatch();

	nest_once([&] {
		keys.second_key = true;
		dispatch();
		throw std::runtime_error("The commands failed");
	});

	bool thrown = false;
	try {
		CurrentTransition.UpdateTransitions();
	} catch (const std::runtime_error &) {
		thrown = true;
	}
	assert(thrown);

	present();
	assert(ran({false, true, false, true}));
}

void a_hold_key_released_during_its_commands_is_released_after_them()
{
	reset_world();
	TwoKeySection keys(KeyOverrideType::HOLD);
	keys.first_key = true;

	nest_once([&] {
		keys.first_key = false;
		dispatch();
	});
	present();
	assert(ran({false}));
	assert(param() == 10);

	present();
	assert(ran({false, true}));
	assert(param() == 0);
}

}

int main()
{
	key_and_back_of_a_cycle_do_not_run_inside_each_other();
	a_key_pressed_in_a_post_list_gets_its_own_post_list();
	a_key_pressed_again_in_its_post_list_starts_after_it();
	a_second_key_pressed_during_the_commands_waits_for_the_post_list();
	a_waiting_post_list_holds_its_keys_while_another_key_runs();
	two_keys_pressed_in_one_frame_both_start_in_it();
	a_post_list_that_never_runs_releases_its_keys();
	a_post_list_that_throws_releases_its_keys();
	a_hold_key_released_during_its_commands_is_released_after_them();

	ClearInputActions();
}
