#include "OverrideTransition.h"

#include <cfloat>
#include <cmath>
#include <cstdio>

#include "../Runtime/RuntimeBackend.h"
#include "../State/CoreState.h"
#include "PresetOverride.h"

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

	for (auto i = targets->begin(); i != targets->end(); ++i) {
		const float current = ini_param_value(i->first);

		snprintf(buf, sizeof(buf), "%c%.0i", i->first.chr(), i->first.idx);
		LogInfoMessage(" %s: %#.2g -> %#.2g", buf, current, i->second);
		set_transition(params[i->first], current, i->second, now, time, transition_type);
	}
	for (auto j = var_targets->begin(); j != var_targets->end(); ++j) {
		const float current = j->first->fval;

		LogInfoMessage(" %S: %#.2g -> %#.2g", j->first->name.c_str(), current, j->second);
		set_transition(vars[j->first], current, j->second, now, time, transition_type);
	}
	LogInfoMessage("\n");
}

void OverrideTransition::UpdatePresets()
{
	// Deactivate any presets that were not triggered this frame:
	for (auto i = presetOverrides.begin(); i != presetOverrides.end(); ++i)
		i->second.Update();
}

static float UpdateTransition(OverrideTransitionParam *transition, const std::uint64_t now)
{
	std::uint64_t time;
	float percent;

	if (transition->time == -1)
		return FLT_MAX;

	if (transition->time == 0) {
		transition->time = -1;
		return transition->target;
	}

	time = now - transition->activation_time;
	percent = static_cast<float>(time) / transition->time;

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

void OverrideTransition::UpdateTransitions()
{
	const std::uint64_t now = MonotonicMs();

	if (!params.empty())
		update_param_transitions(params, now);

	if (!vars.empty())
		update_var_transitions(vars, now);

	// Run any post command lists from type=activate / cycle now,
	// so that they can see the first frame of the updated value:
	for (const auto i : pending_post_command_lists)
		RunOverrideProgram(*i, true);
	pending_post_command_lists.clear();
}

void OverrideTransition::Stop()
{
	params.clear();
	vars.clear();
}

}
