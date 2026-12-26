// Keys whose command lists dispatch input again, as a Dump does so that a key can abort it.

#include "Core/Input/InputActions.h"
#include "Core/Overrides/Overrides.h"
#include "tests/support/FakeButton.h"
#include "tests/support/RuntimeBackendStubs.h"

#include <cassert>
#include <memory>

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

}

int main()
{
	key_and_back_of_a_cycle_do_not_run_inside_each_other();
	a_key_pressed_in_a_post_list_gets_its_own_post_list();

	ClearInputActions();
}
