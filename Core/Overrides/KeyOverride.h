#pragma once

#include <memory>
#include <utility>
#include <vector>

#include "../Input/InputListener.h"
#include "Override.h"

namespace xxmi {

class KeyOverride : public InputListener, public Override {
public:
	explicit KeyOverride(const KeyOverrideType type) :
		type(type)
	{}
	KeyOverride(KeyOverrideType type, OverrideParams *params, OverrideVars *vars,
			int transition, int release_transition,
			TransitionType transition_type,
			TransitionType release_transition_type,
			bool is_conditional, ExpressionNodePtr condition,
			ScriptProgram activate_command_list, ScriptProgram deactivate_command_list) :
		Override(params, vars,
				transition, release_transition,
				transition_type, release_transition_type,
				is_conditional, std::move(condition),
				std::move(activate_command_list), std::move(deactivate_command_list)),
		type(type)
	{}

	void DownEvent() override;
	void UpEvent() override;

private:
	KeyOverrideType type;
};

class KeyOverrideCycle : public InputListener {
public:
	bool wrap = true;
	bool smart = true;

	void AddPreset(const KeyOverride &preset);

	void DownEvent() override;
	void BackEvent();
	void UpdateCurrent();

private:
	std::vector<KeyOverride> presets;
	int current = -1;
};

class KeyOverrideCycleBack : public InputListener {
public:
	explicit KeyOverrideCycleBack(std::shared_ptr<KeyOverrideCycle> cycle) :
		cycle(std::move(cycle))
	{}

	void DownEvent() override;

private:
	std::shared_ptr<KeyOverrideCycle> cycle;
};

}
