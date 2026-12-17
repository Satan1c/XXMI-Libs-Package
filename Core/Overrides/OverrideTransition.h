#pragma once

#include <cfloat>
#include <cstdint>
#include <map>

#include "OverrideTypes.h"

namespace xxmi {

struct OverrideTransitionParam
{
	float start;
	float target;
	std::uint64_t activation_time;
	int time;
	TransitionType transition_type;

	OverrideTransitionParam() :
		start(FLT_MAX),
		target(FLT_MAX),
		activation_time(0),
		time(-1),
		transition_type(TransitionType::LINEAR)
	{}
};

class OverrideTransition
{
public:
	std::map<OverrideParam, OverrideTransitionParam> params;
	std::map<ScriptVariable*, OverrideTransitionParam> vars;

	void ScheduleTransition(OverrideParams *targets, OverrideVars *var_targets,
			int time, TransitionType transition_type);
	static void UpdatePresets();
	void UpdateTransitions();
	void Stop();
};

// We only use a single transition instance to simplify the edge cases,
// and answer what happens when we have overlapping transitions:
// there can only be one active transition for each parameter.
extern OverrideTransition CurrentTransition;

}
