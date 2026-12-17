#pragma once

#include <map>
#include <string>
#include <unordered_set>

#include "Override.h"

namespace xxmi {

class PresetOverride : public Override {
public:
	PresetOverride() :
		Override(),
		unique_triggers_required(0),
		triggered(false),
		excluded(false)
	{}

	void Trigger(ScriptCommand *triggered_from);
	void Exclude();
	void Update();

	unsigned unique_triggers_required;

private:
	bool triggered;
	bool excluded;
	std::unordered_set<ScriptCommand*> triggers_this_frame;
};

// Sorted map, so that if multiple presets affect the same thing,
// the results will be consistent:
typedef std::map<std::wstring, PresetOverride> PresetOverrideMap;
extern PresetOverrideMap presetOverrides;

}
