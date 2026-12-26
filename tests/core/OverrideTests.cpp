#include "Core/Overrides/Overrides.h"
#include "Core/State/CoreState.h"
#include "tests/support/RuntimeBackendStubs.h"

#include <cassert>
#include <cmath>
#include <initializer_list>
#include <vector>

using namespace xxmi;
using Component = core::IniParamComponent::Type;

namespace {

const OverrideParam kX(0, Component::X);
constexpr std::uint64_t kStart = 1000;

class ConditionNode : public ExpressionNode {
public:
	float value;

	explicit ConditionNode(const float value) : value(value) {}

	float evaluate(ExecutionContext *) override { return value; }
	bool static_evaluate(float *, bool) override { return false; }
	bool optimise(ExpressionNodePtr *) override { return false; }
};

class DummyCommand : public ScriptCommand {
public:
	void run(ExecutionContext &) override {}
};

float &param()
{
	return *IniParamSlot(kX.slot());
}

bool near(const float a, const float b)
{
	return std::fabs(a - b) < 1e-4f;
}

// The overrides, transitions and save areas are process-wide, as in the DLL.
void reset_world()
{
	OverrideSave.Reset();
	presetOverrides.clear();
	pending_post_command_lists.clear();
	test::ResetOverrideStubs();
	test::SetMonotonicMs(kStart);
	for (std::size_t i = 0; i < 64; i++)
		*IniParamSlot(i) = 0;
	core_state().config.user_config_dirty = false;
}

KeyOverride make_key(const KeyOverrideType type, const float target, const int transition = 0, const int release_transition = 0,
		const TransitionType transition_type = TransitionType::LINEAR,
		const ExpressionNodePtr &condition = nullptr)
{
	OverrideParams params{{kX, target}};
	OverrideVars vars;

	return {type, &params, &vars, transition, release_transition,
			transition_type, transition_type, condition != nullptr, condition,
			ScriptProgram(), ScriptProgram()};
}

// The order the swap chain runs them on present:
void present()
{
	OverrideTransition::UpdatePresets();
	CurrentTransition.UpdateTransitions();
}

void advance_to(const std::uint64_t now_ms)
{
	test::SetMonotonicMs(now_ms);
}

std::size_t runs()
{
	return test::OverrideProgramRuns().size();
}

void activate_runs_the_pre_list_now_and_the_post_list_after_the_transition()
{
	reset_world();
	param() = 1;
	KeyOverride key = make_key(KeyOverrideType::ACTIVATE, 5);

	key.DownEvent();

	// The pre list runs at the key press, before any value changed:
	assert(runs() == 1);
	assert(test::OverrideProgramRuns()[0].program == &key.activate_command_list);
	assert(!test::OverrideProgramRuns()[0].post);
	assert(param() == 1);

	present();

	// The post list runs after the transition update, so it sees the new value:
	assert(param() == 5);
	assert(runs() == 2);
	assert(test::OverrideProgramRuns()[1].program == &key.deactivate_command_list);
	assert(test::OverrideProgramRuns()[1].post);
	assert(pending_post_command_lists.empty());

	// Both lists of the activation share its ledger, so their gates skip together:
	assert(test::OverrideProgramRuns()[0].pre_skips == &key.pre_skips);
	assert(test::OverrideProgramRuns()[1].pre_skips == &key.pre_skips);

	// type=activate never restores:
	key.UpEvent();
	present();
	assert(param() == 5);
	assert(runs() == 2);
}

void condition_gates_activate_and_toggle_in_both_directions()
{
	reset_world();
	const auto condition = std::make_shared<ConditionNode>(0);
	KeyOverride activate = make_key(KeyOverrideType::ACTIVATE, 5, 0, 0, TransitionType::LINEAR, condition);
	KeyOverride toggle = make_key(KeyOverrideType::TOGGLE, 7, 0, 0, TransitionType::LINEAR, condition);

	activate.DownEvent();
	assert(runs() == 0);
	assert(CurrentTransition.params.empty());

	condition->value = 1;
	activate.DownEvent();
	assert(runs() == 1);
	present();
	assert(param() == 5);

	toggle.DownEvent();
	present();
	assert(param() == 7);

	// A failing condition also blocks the toggle from switching off,
	// where a hold release is unconditional:
	condition->value = 0;
	toggle.DownEvent();
	present();
	assert(param() == 7);

	condition->value = 1;
	toggle.DownEvent();
	present();
	assert(param() == 5);
}

void toggle_restores_the_saved_value_and_runs_the_post_list_now()
{
	reset_world();
	param() = 1;
	KeyOverride key = make_key(KeyOverrideType::TOGGLE, 5);

	key.DownEvent();
	present();
	assert(param() == 5);
	assert(runs() == 1);

	key.DownEvent();
	assert(runs() == 2);
	assert(test::OverrideProgramRuns()[1].program == &key.deactivate_command_list);
	assert(test::OverrideProgramRuns()[1].post);
	present();
	assert(param() == 1);

	// An explicit deactivate list never goes through the pending lists:
	assert(runs() == 2);
}

void hold_activates_on_press_and_deactivates_on_release_once()
{
	reset_world();
	param() = 1;
	KeyOverride key = make_key(KeyOverrideType::HOLD, 5);

	key.UpEvent();
	assert(runs() == 0);

	key.DownEvent();
	present();
	assert(param() == 5);

	key.UpEvent();
	present();
	assert(param() == 1);
	assert(runs() == 2);

	key.UpEvent();
	assert(runs() == 2);
}

void an_activation_forgets_skips_an_earlier_one_left_unpaired()
{
	reset_world();
	KeyOverride key = make_key(KeyOverrideType::HOLD, 5);
	const int gate = 0;

	key.DownEvent();
	note_pre_skip(key.pre_skips, &gate, true);
	key.UpEvent();

	// The deactivation of this pair finds the skip its own pre run left:
	assert(take_pre_skip(key.pre_skips, &gate));

	note_pre_skip(key.pre_skips, &gate, true);
	key.DownEvent();
	assert(!take_pre_skip(key.pre_skips, &gate));
}

void cycle_steps_forward_wraps_and_steps_back()
{
	reset_world();
	const auto cycle = std::make_shared<KeyOverrideCycle>();
	KeyOverrideCycleBack back(cycle);
	for (const float value : {10.0f, 20.0f, 30.0f})
		cycle->AddPreset(make_key(KeyOverrideType::CYCLE, value));

	const float expected_forward[] = {10, 20, 30, 10};
	for (const float value : expected_forward) {
		cycle->DownEvent();
		present();
		assert(param() == value);
	}

	back.DownEvent();
	present();
	assert(param() == 30);

	// Back from the first preset wraps to the last:
	cycle->DownEvent();
	present();
	assert(param() == 10);
	back.DownEvent();
	present();
	assert(param() == 30);
}

void cycle_without_wrap_stops_at_both_ends()
{
	reset_world();
	const auto cycle = std::make_shared<KeyOverrideCycle>();
	KeyOverrideCycleBack back(cycle);
	cycle->wrap = false;
	for (const float value : {10.0f, 20.0f})
		cycle->AddPreset(make_key(KeyOverrideType::CYCLE, value));

	cycle->DownEvent();
	cycle->DownEvent();
	present();
	assert(param() == 20);

	std::size_t before = runs();
	cycle->DownEvent();
	assert(runs() == before);

	back.DownEvent();
	present();
	assert(param() == 10);

	before = runs();
	back.DownEvent();
	assert(runs() == before);
}

void a_smart_cycle_resyncs_to_the_preset_matching_reality()
{
	for (const bool smart : {true, false}) {
		reset_world();
		const auto cycle = std::make_shared<KeyOverrideCycle>();
		cycle->smart = smart;
		for (const float value : {1.0f, 2.0f, 3.0f})
			cycle->AddPreset(make_key(KeyOverrideType::CYCLE, value));

		cycle->DownEvent();
		present();
		assert(param() == 1);

		// Something else moved the value onto the last preset:
		param() = 3;
		cycle->DownEvent();
		present();

		// Smart: resynced to preset 2, so the next press wraps to preset 0:
		assert(param() == (smart ? 1.0f : 2.0f));
	}
}

// The preset without values stands for a cycle value that only has a Run.
KeyOverride make_run_only_key()
{
	OverrideParams params;
	OverrideVars vars;

	return {KeyOverrideType::CYCLE, &params, &vars, 0, 0,
			TransitionType::LINEAR, TransitionType::LINEAR, false, nullptr,
			ScriptProgram(), ScriptProgram()};
}

// Each preset has its own activation list, at a fixed offset from the first.
std::ptrdiff_t preset_distance(const std::size_t first_run, const std::size_t second_run)
{
	const auto &all = test::OverrideProgramRuns();
	const auto address = [&](const std::size_t run) { return reinterpret_cast<std::intptr_t>(all[run].program); };

	return (address(second_run) - address(first_run)) / static_cast<std::ptrdiff_t>(sizeof(KeyOverride));
}

void a_run_only_cycle_starts_at_its_first_value()
{
	reset_world();
	KeyOverrideCycle cycle;
	for (int i = 0; i < 3; i++)
		cycle.AddPreset(make_run_only_key());

	for (int press = 0; press < 4; press++)
		cycle.DownEvent();

	// The fourth press wraps, so the first one ran value 1 and not value 2:
	assert(preset_distance(0, 1) == 1);
	assert(preset_distance(0, 2) == 2);
	assert(preset_distance(0, 3) == 0);
}

void a_smart_cycle_steps_through_a_value_that_sets_nothing()
{
	reset_world();
	KeyOverrideCycle cycle;
	cycle.AddPreset(make_key(KeyOverrideType::CYCLE, 1));
	cycle.AddPreset(make_run_only_key());
	cycle.AddPreset(make_key(KeyOverrideType::CYCLE, 3));

	for (const float value : {1.0f, 1.0f, 3.0f, 1.0f}) {
		cycle.DownEvent();
		present();
		assert(param() == value);
	}

	// A value that sets nothing matches everything, so it is no target for a resync:
	param() = 9;
	cycle.DownEvent();
	present();
	assert(param() == 9);
	cycle.DownEvent();
	present();
	assert(param() == 3);
}

void a_blocked_cycle_stays_at_its_value()
{
	reset_world();
	const auto cycle = std::make_shared<KeyOverrideCycle>();
	KeyOverrideCycleBack back(cycle);
	const auto condition = std::make_shared<ConditionNode>(0);
	// Not smart, so that no resync hides a wrong step:
	cycle->smart = false;
	for (const float value : {1.0f, 2.0f, 3.0f})
		cycle->AddPreset(make_key(KeyOverrideType::CYCLE, value, 0, 0, TransitionType::LINEAR, condition));

	const auto press = [&](InputListener &key, const float allowed) {
		condition->value = allowed;
		key.DownEvent();
		present();
		return param();
	};

	assert(press(*cycle, 0) == 0);
	assert(press(*cycle, 1) == 1);
	assert(press(*cycle, 0) == 1);
	assert(press(back, 0) == 1);
	assert(press(*cycle, 1) == 2);
	assert(press(back, 0) == 2);
	assert(press(back, 1) == 1);
}

// Values 1, 2 and so on, each with its own condition.
std::shared_ptr<KeyOverrideCycle> make_conditional_cycle(const std::vector<std::shared_ptr<ConditionNode>> &conditions)
{
	const auto cycle = std::make_shared<KeyOverrideCycle>();
	float value = 0;

	for (const auto &condition : conditions)
		cycle->AddPreset(make_key(KeyOverrideType::CYCLE, ++value, 0, 0, TransitionType::LINEAR, condition));

	return cycle;
}

std::vector<std::shared_ptr<ConditionNode>> make_conditions(const std::initializer_list<float> values)
{
	std::vector<std::shared_ptr<ConditionNode>> conditions;

	for (const float value : values)
		conditions.push_back(std::make_shared<ConditionNode>(value));

	return conditions;
}

float value_after_press(InputListener &key)
{
	key.DownEvent();
	present();
	return param();
}

void a_cycle_skips_values_whose_own_condition_is_false()
{
	for (const bool smart : {true, false}) {
		reset_world();
		const auto conditions = make_conditions({0, 1, 0, 1});
		const auto cycle = make_conditional_cycle(conditions);
		KeyOverrideCycleBack back(cycle);
		cycle->smart = smart;

		// The first press skips too, and the wrap goes past value 1:
		for (const float value : {2.0f, 4.0f, 2.0f})
			assert(value_after_press(*cycle) == value);
		for (const float value : {4.0f, 2.0f})
			assert(value_after_press(back) == value);

		// With none left nothing runs, and the cycle continues from the same value:
		conditions[1]->value = conditions[3]->value = 0;
		const std::size_t before = runs();
		assert(value_after_press(*cycle) == 2);
		assert(value_after_press(back) == 2);
		assert(runs() == before);

		conditions[2]->value = 1;
		assert(value_after_press(*cycle) == 3);
	}
}

void a_cycle_going_back_starts_at_its_last_allowed_value()
{
	reset_world();
	KeyOverrideCycleBack back(make_conditional_cycle(make_conditions({1, 1, 0})));

	assert(value_after_press(back) == 2);
}

void a_cycle_without_wrap_does_not_skip_past_its_ends()
{
	reset_world();
	const auto cycle = make_conditional_cycle(make_conditions({0, 1, 1, 0}));
	KeyOverrideCycleBack back(cycle);
	cycle->wrap = false;

	for (const float value : {2.0f, 3.0f, 3.0f})
		assert(value_after_press(*cycle) == value);
	for (const float value : {2.0f, 2.0f})
		assert(value_after_press(back) == value);
}

void a_smart_cycle_skips_from_the_value_it_resynced_to()
{
	reset_world();
	const auto cycle = make_conditional_cycle(make_conditions({1, 1, 0, 0, 1}));

	assert(value_after_press(*cycle) == 1);

	// Something else set value 3, which its condition does not allow the cycle itself to pick:
	param() = 3;
	assert(value_after_press(*cycle) == 5);
}

void a_shared_condition_is_read_once_per_press()
{
	// Stands for a condition with random() in it: true at every second read.
	class AlternatingNode : public ConditionNode {
	public:
		AlternatingNode() : ConditionNode(1) {}

		float evaluate(ExecutionContext *) override { return value = 1 - value; }
	};

	reset_world();
	const auto condition = std::make_shared<AlternatingNode>();
	const auto cycle = make_conditional_cycle({condition, condition, condition});

	for (const float value : {0.0f, 1.0f, 1.0f, 2.0f})
		assert(value_after_press(*cycle) == value);
}

void a_preset_activates_once_while_triggered_and_deactivates_when_not()
{
	reset_world();
	param() = 1;
	PresetOverride &preset = presetOverrides[L"presetfoo"];
	preset.mOverrideParams[kX] = 7;
	DummyCommand a;

	for (int frame = 0; frame < 3; frame++) {
		preset.Trigger(&a);
		present();
		assert(param() == 7);
	}
	assert(runs() == 1);
	assert(test::OverrideProgramRuns()[0].program == &preset.activate_command_list);

	present();
	assert(param() == 1);
	assert(runs() == 2);
	assert(test::OverrideProgramRuns()[1].program == &preset.deactivate_command_list);
	assert(test::OverrideProgramRuns()[1].post);
}

void a_preset_waits_for_its_unique_triggers_each_frame()
{
	reset_world();
	PresetOverride &preset = presetOverrides[L"presetfoo"];
	preset.mOverrideParams[kX] = 7;
	preset.unique_triggers_required = 2;
	DummyCommand a, b;

	// The same command twice is one trigger:
	preset.Trigger(&a);
	preset.Trigger(&a);
	present();
	assert(runs() == 0);
	assert(param() == 0);

	// Triggers do not carry over between frames:
	preset.Trigger(&b);
	present();
	assert(runs() == 0);

	preset.Trigger(&a);
	preset.Trigger(&b);
	present();
	assert(runs() == 1);
	assert(param() == 7);
}

void an_exclusion_wins_over_a_trigger_for_that_frame()
{
	reset_world();
	PresetOverride &preset = presetOverrides[L"presetfoo"];
	preset.mOverrideParams[kX] = 7;
	DummyCommand a;

	preset.Trigger(&a);
	preset.Exclude();
	present();
	assert(runs() == 0);

	preset.Trigger(&a);
	present();
	assert(param() == 7);

	preset.Trigger(&a);
	preset.Exclude();
	present();
	assert(runs() == 2);
	assert(param() == 0);
}

void linear_transition_at_start_midpoint_and_end()
{
	reset_world();
	param() = 0;
	KeyOverride key = make_key(KeyOverrideType::ACTIVATE, 10, 100, 0, TransitionType::LINEAR);

	key.DownEvent();

	advance_to(kStart);
	present();
	assert(param() == 0);
	assert(CurrentTransition.params.size() == 1);

	advance_to(kStart + 50);
	present();
	assert(near(param(), 5));

	// The end lands exactly on the target and drops the entry:
	advance_to(kStart + 100);
	present();
	assert(param() == 10);
	assert(CurrentTransition.params.empty());
	assert(test::IniParamUploads() == 3);

	// A finished transition no longer writes, or uploads:
	param() = 3;
	advance_to(kStart + 500);
	present();
	assert(param() == 3);
	assert(test::IniParamUploads() == 3);
}

void cosine_transition_at_start_quarter_midpoint_and_end()
{
	reset_world();
	param() = 0;
	KeyOverride key = make_key(KeyOverrideType::ACTIVATE, 10, 100, 0, TransitionType::COSINE);

	key.DownEvent();

	advance_to(kStart);
	present();
	assert(param() == 0);

	// (1 - cos(pi / 4)) / 2 of the way:
	advance_to(kStart + 25);
	present();
	assert(near(param(), 1.4644661f));

	advance_to(kStart + 50);
	present();
	assert(near(param(), 5));

	advance_to(kStart + 150);
	present();
	assert(param() == 10);
}

void a_zero_time_transition_lands_on_the_next_update()
{
	reset_world();
	KeyOverride key = make_key(KeyOverrideType::ACTIVATE, 10);

	key.DownEvent();
	advance_to(kStart + 7);
	present();

	assert(param() == 10);
	assert(CurrentTransition.params.empty());
}

void the_transition_clock_starts_at_the_key_press_and_the_start_is_read_then()
{
	reset_world();
	param() = 2;
	KeyOverride key = make_key(KeyOverrideType::ACTIVATE, 10, 100);

	advance_to(5000);
	key.DownEvent();

	// The first update is half way through, not at the beginning:
	param() = 4;
	advance_to(5050);
	present();
	assert(near(param(), 6));
	assert(CurrentTransition.params.at(kX).start == 2);
	assert(CurrentTransition.params.at(kX).activation_time == 5000);
}

void a_release_transition_goes_back_to_the_saved_value()
{
	reset_world();
	param() = 2;
	KeyOverride key = make_key(KeyOverrideType::HOLD, 10, 0, 100);

	key.DownEvent();
	present();
	assert(param() == 10);

	key.UpEvent();
	advance_to(kStart + 50);
	present();
	assert(near(param(), 6));

	advance_to(kStart + 100);
	present();
	assert(param() == 2);
}

void variables_mark_the_user_config_dirty_only_when_persistent_and_changed()
{
	reset_world();
	ScriptVariable persistent(L"p", 0, VariableFlags::PERSIST);
	ScriptVariable plain(L"q", 0, VariableFlags::NONE);
	OverrideParams params;
	OverrideVars vars{{&persistent, 4.0f}, {&plain, 4.0f}};

	CurrentTransition.ScheduleTransition(&params, &vars, 0, TransitionType::LINEAR);
	CurrentTransition.UpdateTransitions();
	assert(persistent.fval == 4 && plain.fval == 4);
	assert(core_state().config.user_config_dirty);
	assert(CurrentTransition.vars.empty());

	// A variable-only update uploads no ini params:
	assert(test::IniParamUploads() == 0);

	core_state().config.user_config_dirty = false;
	CurrentTransition.ScheduleTransition(&params, &vars, 0, TransitionType::LINEAR);
	CurrentTransition.UpdateTransitions();
	assert(!core_state().config.user_config_dirty);

	vars = {{&plain, 9.0f}};
	CurrentTransition.ScheduleTransition(&params, &vars, 0, TransitionType::LINEAR);
	CurrentTransition.UpdateTransitions();
	assert(plain.fval == 9);
	assert(!core_state().config.user_config_dirty);
}

void the_last_release_restores_the_original_value_whatever_the_order()
{
	reset_world();
	param() = 1;
	KeyOverride a = make_key(KeyOverrideType::HOLD, 2);
	KeyOverride b = make_key(KeyOverrideType::HOLD, 3);

	a.DownEvent();
	present();
	b.DownEvent();
	present();
	assert(param() == 3);

	// b saved 2, the value a had set:
	assert(b.mSavedParams.at(kX) == 2);

	a.UpEvent();
	present();
	b.UpEvent();
	present();

	// b's own save would give 2; the global save area gives the original:
	assert(b.mSavedParams.at(kX) == 1);
	assert(param() == 1);
	assert(OverrideSave.params.empty());
}

void a_save_during_a_transition_keeps_the_target_not_the_intermediate_value()
{
	reset_world();
	param() = 0;
	KeyOverride a = make_key(KeyOverrideType::HOLD, 10, 100);
	KeyOverride b = make_key(KeyOverrideType::HOLD, 20);

	a.DownEvent();
	advance_to(kStart + 10);
	present();
	assert(param() > 0 && param() < 10);

	b.DownEvent();
	assert(b.mSavedParams.at(kX) == 10);
}

void resetting_the_save_area_stops_the_running_transition()
{
	reset_world();
	KeyOverride key = make_key(KeyOverrideType::HOLD, 10, 100);

	key.DownEvent();
	assert(!OverrideSave.params.empty());
	assert(!CurrentTransition.params.empty());

	OverrideSave.Reset();
	assert(OverrideSave.params.empty());
	assert(CurrentTransition.params.empty());

	advance_to(kStart + 50);
	present();
	assert(param() == 0);
}

void a_restore_below_zero_leaves_the_value_alone()
{
	OverrideGlobalSaveParam save;
	float val = 7;

	assert(save.Restore(&val) == -1);
	assert(val == 7);
}

}

int main()
{
	activate_runs_the_pre_list_now_and_the_post_list_after_the_transition();
	condition_gates_activate_and_toggle_in_both_directions();
	toggle_restores_the_saved_value_and_runs_the_post_list_now();
	hold_activates_on_press_and_deactivates_on_release_once();
	an_activation_forgets_skips_an_earlier_one_left_unpaired();
	cycle_steps_forward_wraps_and_steps_back();
	cycle_without_wrap_stops_at_both_ends();
	a_smart_cycle_resyncs_to_the_preset_matching_reality();
	a_run_only_cycle_starts_at_its_first_value();
	a_smart_cycle_steps_through_a_value_that_sets_nothing();
	a_blocked_cycle_stays_at_its_value();
	a_cycle_skips_values_whose_own_condition_is_false();
	a_cycle_going_back_starts_at_its_last_allowed_value();
	a_cycle_without_wrap_does_not_skip_past_its_ends();
	a_smart_cycle_skips_from_the_value_it_resynced_to();
	a_shared_condition_is_read_once_per_press();
	a_preset_activates_once_while_triggered_and_deactivates_when_not();
	a_preset_waits_for_its_unique_triggers_each_frame();
	an_exclusion_wins_over_a_trigger_for_that_frame();
	linear_transition_at_start_midpoint_and_end();
	cosine_transition_at_start_quarter_midpoint_and_end();
	a_zero_time_transition_lands_on_the_next_update();
	the_transition_clock_starts_at_the_key_press_and_the_start_is_read_then();
	a_release_transition_goes_back_to_the_saved_value();
	variables_mark_the_user_config_dirty_only_when_persistent_and_changed();
	the_last_release_restores_the_original_value_whatever_the_order();
	a_save_during_a_transition_keeps_the_target_not_the_intermediate_value();
	resetting_the_save_area_stops_the_running_transition();
	a_restore_below_zero_leaves_the_value_alone();
}
