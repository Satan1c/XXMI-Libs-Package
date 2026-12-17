#pragma once

#include <vector>

#include "../Expressions/ExpressionNode.h"
#include "../Runtime/ScriptProgram.h"
#include "OverrideTypes.h"

namespace xxmi {

class Override {
public:
	// Filled in by the backend's ini parser.
	int transition = 0;
	int release_transition = 0;
	TransitionType transition_type = TransitionType::LINEAR;
	TransitionType release_transition_type = TransitionType::LINEAR;

	bool is_conditional = false;
	ExpressionNodePtr condition;

	ScriptProgram activate_command_list;
	ScriptProgram deactivate_command_list;

	OverrideParams mOverrideParams;
	OverrideVars mOverrideVars;

	OverrideParams mSavedParams;
	OverrideVars mSavedVars;

	Override();
	Override(OverrideParams *params, OverrideVars *vars, int transition, int release_transition,
		 TransitionType transition_type,
		 TransitionType release_transition_type,
		 bool is_conditional, ExpressionNodePtr condition,
		 ScriptProgram activate_command_list, ScriptProgram deactivate_command_list);

	void Activate(bool override_has_deactivate_condition);
	void Deactivate();
	void Toggle();
	bool MatchesCurrent();

protected:
	bool active;

private:
	bool ConditionBlocks() const;
};

// The post lists of type=activate / cycle overrides,
// run after the next UpdateTransitions() so that they see the newly set values.
extern std::vector<ScriptProgram*> pending_post_command_lists;

}
