#include "Core/Overrides/Overrides.h"
#include <utility>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"

namespace xxmi {

std::vector<PendingPostRun> pending_post_command_lists;

Override::Override() :
	active(false)
{
}

Override::Override(OverrideParams *params, OverrideVars *vars, const int transition, const int release_transition,
		TransitionType transition_type,
		TransitionType release_transition_type,
		const bool is_conditional, ExpressionNodePtr condition,
		ScriptProgram activate_command_list, ScriptProgram deactivate_command_list) :
	transition(transition),
	release_transition(release_transition),
	transition_type(transition_type),
	release_transition_type(release_transition_type),
	is_conditional(is_conditional),
	condition(std::move(condition)),
	activate_command_list(std::move(activate_command_list)),
	deactivate_command_list(std::move(deactivate_command_list)),
	mOverrideParams(*params),
	mOverrideVars(*vars),
	active(false)
{
}

bool Override::ConditionBlocks() const
{
	return is_conditional && condition->evaluate(nullptr) == 0;
}

bool Override::MatchesCurrent()
{
	float val;

	for (const auto &[param, expected] : mOverrideParams) {
		const auto pending = CurrentTransition.params.find(param);
		if (pending != CurrentTransition.params.end() && pending->second.time != -1)
			val = pending->second.target;
		else
			val = ini_param_value(param);

		if (expected != val)
			return false;
	}

	for (const auto &[variable, expected] : mOverrideVars) {
		const auto pending = CurrentTransition.vars.find(variable);
		if (pending != CurrentTransition.vars.end() && pending->second.time != -1)
			val = pending->second.target;
		else
			val = variable->fval;

		if (expected != val)
			return false;
	}

	return true;
}

bool Override::Activate(const bool override_has_deactivate_condition, const CommandRun &run)
{
	if (ConditionBlocks()) {
		LogInfoMessage("Skipping override activation: condition not met\n");
		return false;
	}

	LogInfoMessage("User key activation -->\n");

	if (override_has_deactivate_condition) {
		active = true;
		OverrideSave.Save(this);
	}

	CurrentTransition.ScheduleTransition(
			&mOverrideParams,
			&mOverrideVars,
			transition,
			transition_type);

	// Skips of an earlier activation that never reached its post list must not skip this one:
	pre_skips.clear();
	RunOverrideProgram(activate_command_list, false, pre_skips);
	if (!override_has_deactivate_condition) {
		// type=activate or type=cycle that don't have an explicit deactivate.
		// We run their post lists after the upcoming UpdateTransitions(),
		// so that they can see the newly set values
		pending_post_command_lists.push_back({&deactivate_command_list, &pre_skips, run});
	}

	return true;
}

void Override::Deactivate()
{
	if (!active) {
		LogInfoMessage("Skipping override deactivation: not active\n");
		return;
	}

	LogInfoMessage("User key deactivation <--\n");

	active = false;
	OverrideSave.Restore(this);

	CurrentTransition.ScheduleTransition(
			&mSavedParams,
			&mSavedVars,
			release_transition,
			release_transition_type);

	RunOverrideProgram(deactivate_command_list, true, pre_skips);
}

void Override::Toggle()
{
	if (ConditionBlocks()) {
		LogInfoMessage("Skipping toggle override: condition not met\n");
		return;
	}

	if (active)
		return Deactivate();
	Activate(true);
}

}

namespace xxmi {

OverrideGlobalSave OverrideSave;

OverrideGlobalSaveParam::OverrideGlobalSaveParam() :
	save(FLT_MAX),
	refcount(0)
{
}

float OverrideGlobalSaveParam::Reset()
{
	const float ret = save;

	save = FLT_MAX;
	refcount = 0;

	return ret;
}

void OverrideGlobalSave::Reset()
{
	params.clear();
	vars.clear();

	// A current transition must not keep changing the parameters after the reset:
	CurrentTransition.Stop();
}

void OverrideGlobalSaveParam::Save(const float val)
{
	if (!refcount)
		save = val;
	refcount++;
}

// Saves the current values for each parameter to the override's local save area,
// and the global save area (if nothing is already saved there).
// If a parameter is currently in a transition,
// the target value of that transition is used instead of the current value.
// This prevents an intermediate transition value from being saved and restored later
// (e.g. if rapidly pressing RMB with a release_transition set).

void OverrideGlobalSave::Save(Override *preset)
{
	float val;

	for (auto i = preset->mOverrideParams.begin(); i != preset->mOverrideParams.end(); ++i) {
		const auto transition = CurrentTransition.params.find(i->first);
		if (transition != CurrentTransition.params.end() && transition->second.time != -1)
			val = transition->second.target;
		else
			val = ini_param_value(i->first);

		preset->mSavedParams[i->first] = val;
		params[i->first].Save(val);
	}

	for (auto j = preset->mOverrideVars.begin(); j != preset->mOverrideVars.end(); ++j) {
		const auto transition = CurrentTransition.vars.find(j->first);
		if (transition != CurrentTransition.vars.end() && transition->second.time != -1)
			val = transition->second.target;
		else
			val = j->first->fval;

		preset->mSavedVars[j->first] = val;
		vars[j->first].Save(val);
	}
}

int OverrideGlobalSaveParam::Restore(float *val)
{
	refcount--;

	if (!refcount) {
		if (val)
			*val = save;
		save = FLT_MAX;
	} else if (refcount < 0) {
		LogInfoMessage("BUG! OverrideGlobalSaveParam refcount < 0!\n");
	}

	return refcount;
}

void OverrideGlobalSave::Restore(Override *preset)
{
	// This replaces the local saved values in the override with the global ones.
	// It applies to any parameters where this is the last override being deactivated.
	// This ensures that we will finally restore the original value,
	// even if keys were held and released in a bad order,
	// or a local value was saved in the middle of a transition.

	for (auto next = begin(params), i = next; i != end(params); i = next) {
		++next;
		const auto j = preset->mOverrideParams.find(i->first);
		if (j != preset->mOverrideParams.end()) {
			if (!i->second.Restore(&preset->mSavedParams[i->first])) {
				LogDebugMessage("removed ini param %c%.0i save area\n", i->first.chr(), i->first.idx);
				next = params.erase(i);
			}
		}
	}

	for (auto next = begin(vars), k = next; k != end(vars); k = next) {
		++next;
		const auto l = preset->mOverrideVars.find(k->first);
		if (l != preset->mOverrideVars.end()) {
			if (!k->second.Restore(&preset->mSavedVars[k->first])) {
				LogDebugMessage("removed var %S save area\n", k->first->name.c_str());
				next = vars.erase(k);
			}
		}
	}
}

}

namespace xxmi {

OverrideTransition CurrentTransition;

static constexpr double PI = 3.14159265358979323846;

static void set_transition(OverrideTransitionParam &transition,
		const float current, const float val, const std::uint64_t now, const int time,
		const TransitionType transition_type)
{
	transition.start = current;
	transition.target = val;
	transition.activation_time = now;
	transition.time = time;
	transition.transition_type = transition_type;
}

void OverrideTransition::ScheduleTransition(
		OverrideParams *targets,
		OverrideVars *var_targets,
		const int time, const TransitionType transition_type)
{
	const std::uint64_t now = MonotonicMs();
	char buf[8];

	LogInfoMessage(" Override");
	if (time) {
		LogInfoMessage(" transition: %ims", time);
		LogInfoMessage(" transition_type: %s",
			core::lookup_enum_name<const char *, TransitionType>(TransitionTypeNames, transition_type));
	}

	for (const auto &[param, target] : *targets) {
		const float current = ini_param_value(param);

		snprintf(buf, sizeof(buf), "%c%.0i", param.chr(), param.idx);
		LogInfoMessage(" %s: %#.2g -> %#.2g", buf, current, target);
		set_transition(params[param], current, target, now, time, transition_type);
	}
	for (const auto &[variable, target] : *var_targets) {
		const float current = variable->fval;

		LogInfoMessage(" %S: %#.2g -> %#.2g", variable->name.c_str(), current, target);
		set_transition(vars[variable], current, target, now, time, transition_type);
	}
	LogInfoMessage("\n");
}

void OverrideTransition::UpdatePresets()
{
	// Deactivate any presets that were not triggered this frame:
	for (auto &preset : presetOverrides)
		preset.second.Update();
}

static float UpdateTransition(OverrideTransitionParam *transition, const std::uint64_t now)
{
	if (transition->time == -1)
		return FLT_MAX;

	if (transition->time == 0) {
		transition->time = -1;
		return transition->target;
	}

	std::uint64_t time = now - transition->activation_time;
	float percent = static_cast<float>(time) / static_cast<float>(transition->time);

	if (percent >= 1.0f) {
		transition->time = -1;
		return transition->target;
	}

	if (transition->transition_type == TransitionType::COSINE)
		percent = static_cast<float>((1.0 - std::cos(percent * PI)) / 2.0);

	percent = transition->target * percent + transition->start * (1.0f - percent);

	return percent;
}

static void update_param_transitions(std::map<OverrideParam, OverrideTransitionParam> &params, const std::uint64_t now)
{
	LogDebugMessage(" IniParams remapped to ");
	for (auto i = params.begin(); i != params.end();) {
		const float val = UpdateTransition(&i->second, now);

		ini_param_value(i->first) = val;
		LogDebugMessage("%c%.0i=%#.2g, ", i->first.chr(), i->first.idx, val);
		if (i->second.time == -1)
			i = params.erase(i);
		else
			++i;
	}
	LogDebugMessage("\n");

	UploadIniParams();
}

static void update_var_transitions(std::map<ScriptVariable*, OverrideTransitionParam> &vars, const std::uint64_t now)
{
	LogDebugMessage(" Variables remapped to ");

	for (auto j = vars.begin(); j != vars.end();) {
		const float val = UpdateTransition(&j->second, now);

		if (j->first->fval != val) {
			j->first->fval = val;

			if (j->first->flags & VariableFlags::PERSIST)
				core_state().config.user_config_dirty = true;
		}

		LogDebugMessage("%S=%#.2g, ", j->first->name.c_str(), val);

		if (j->second.time == -1)
			j = vars.erase(j);
		else
			++j;
	}

	LogDebugMessage("\n");
}

static void run_pending_post_lists()
{
	const KeyCommandScope scope;

	auto runs = std::exchange(pending_post_command_lists, {});
	for (PendingPostRun &pending : runs) {
		// Ends with this list, not with the last one:
		const PendingPostRun run = std::move(pending);

		RunOverrideProgram(*run.program, true, *run.pre_skips);
	}
}

void OverrideTransition::UpdateTransitions()
{
	const std::uint64_t now = MonotonicMs();

	if (!params.empty())
		update_param_transitions(params, now);

	if (!vars.empty())
		update_var_transitions(vars, now);

	// Run any post command lists from type=activate / cycle now,
	// so that they can see the first frame of the updated value:
	run_pending_post_lists();

	// A post list that dumps dispatches input, which can activate more keys.
	// Their post lists cannot wait for the next frame: a config reload before it frees the keys.
	if (!pending_post_command_lists.empty())
		UpdateTransitions();
}

void OverrideTransition::Stop()
{
	params.clear();
	vars.clear();
}

}

namespace xxmi {

void KeyOverride::DownEvent()
{
	if (type == KeyOverrideType::TOGGLE)
		return Toggle();

	Activate(type == KeyOverrideType::HOLD && !active, command_run);
}

void KeyOverride::UpEvent()
{
	if (type == KeyOverrideType::HOLD)
		return Deactivate();
}

void KeyOverrideCycle::AddPreset(const KeyOverride &preset)
{
	presets.push_back(preset);
}

void KeyOverrideCycle::UpdateCurrent()
{
	// If everything in the current preset matches reality,
	// or the current transition target, we are good:
	if (current >= 0 && static_cast<size_t>(current) < presets.size() && presets[current].MatchesCurrent())
		return;

	// The current preset doesn't match reality - we've got out of sync.
	// Search for any other presets that do match.
	// One that only has a Run always matches, which says nothing about where the cycle is:
	for (unsigned i = 0; i < presets.size(); i++) {
		if (static_cast<int>(i) != current && presets[i].SetsValues() && presets[i].MatchesCurrent()) {
			LogInfoMessage("Resynced key cycle: %i -> %i\n", current, i);
			current = static_cast<int>(i);
			return;
		}
	}
}

void KeyOverrideCycle::Step(const int direction)
{
	if (presets.empty())
		return;

	if (smart)
		UpdateCurrent();

	const int count = static_cast<int>(presets.size());
	int next = current == -1 && direction < 0 ? count : current;
	const ExpressionNode *blocked_by = nullptr;

	for (int tried = 0; tried < count; tried++) {
		next += direction;
		if (wrap)
			next = (next + count) % count;
		else if (next < 0 || next >= count)
			return;

		KeyOverride &preset = presets[next];

		// Values that share a condition get one answer per press:
		// asking again could pass one with random() in it.
		if (preset.is_conditional && preset.condition.get() == blocked_by)
			continue;

		if (preset.Activate(false, command_run)) {
			current = next;
			return;
		}

		blocked_by = preset.condition.get();
	}
}

void KeyOverrideCycle::DownEvent()
{
	Step(1);
}

void KeyOverrideCycle::BackEvent()
{
	Step(-1);
}

void KeyOverrideCycleBack::DownEvent()
{
	return cycle->BackEvent();
}

}

namespace xxmi {

PresetOverrideMap presetOverrides;

void PresetOverride::Trigger(ScriptCommand *triggered_from)
{
	if (unique_triggers_required) {
		triggers_this_frame.insert(triggered_from);
		if (triggers_this_frame.size() >= unique_triggers_required)
			triggered = true;
	} else {
		triggered = true;
	}
}

void PresetOverride::Exclude()
{
	excluded = true;
}

// Called on present to update the activation status.
// If the preset was triggered this frame it will remain active,
// otherwise it will deactivate.
void PresetOverride::Update()
{
	if (!active && triggered && !excluded)
		Activate(true);
	else if (active && (!triggered || excluded))
		Deactivate();

	if (unique_triggers_required)
		triggers_this_frame.clear();
	triggered = false;
	excluded = false;
}

}
