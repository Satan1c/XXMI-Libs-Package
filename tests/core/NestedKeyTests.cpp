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

}

int main()
{
	key_and_back_of_a_cycle_do_not_run_inside_each_other();

	ClearInputActions();
}
