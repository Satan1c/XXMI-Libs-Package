#include "Override.h"

#include <utility>

#include "OverrideGlobalSave.h"
#include "OverrideTransition.h"

namespace xxmi {

std::vector<ScriptProgram*> pending_post_command_lists;

Override::Override() :
	is_conditional(false),
	active(false)
{
}

Override::Override(OverrideParams *params, OverrideVars *vars, int transition, int release_transition,
		TransitionType transition_type,
		TransitionType release_transition_type,
		bool is_conditional, ExpressionNodePtr condition,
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

bool Override::ConditionBlocks()
{
	return is_conditional && condition->evaluate(nullptr) == 0;
}

bool Override::MatchesCurrent()
{
	float val;

	for (auto i = mOverrideParams.begin(); i != mOverrideParams.end(); ++i) {
		auto transition = CurrentTransition.params.find(i->first);
		if (transition != CurrentTransition.params.end() && transition->second.time != -1)
			val = transition->second.target;
		else
			val = ini_param_value(i->first);

		if (i->second != val)
			return false;
	}

	for (auto j = mOverrideVars.begin(); j != mOverrideVars.end(); ++j) {
		auto transition = CurrentTransition.vars.find(j->first);
		if (transition != CurrentTransition.vars.end() && transition->second.time != -1)
			val = transition->second.target;
		else
			val = j->first->fval;

		if (j->second != val)
			return false;
	}

	return true;
}

void Override::Activate(bool override_has_deactivate_condition)
{
	if (ConditionBlocks()) {
		LogInfoMessage("Skipping override activation: condition not met\n");
		return;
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

	RunOverrideProgram(activate_command_list, false);
	if (!override_has_deactivate_condition) {
		// type=activate or type=cycle that don't have an explicit deactivate.
		// We run their post lists after the upcoming UpdateTransitions(),
		// so that they can see the newly set values
		pending_post_command_lists.emplace_back(&deactivate_command_list);
	}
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

	RunOverrideProgram(deactivate_command_list, true);
}

void Override::Toggle()
{
	if (ConditionBlocks()) {
		LogInfoMessage("Skipping toggle override: condition not met\n");
		return;
	}

	if (active)
		return Deactivate();
	return Activate(true);
}

}
