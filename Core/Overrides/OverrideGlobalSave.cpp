#include "OverrideGlobalSave.h"

#include <cfloat>

#include "Override.h"
#include "OverrideTransition.h"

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
		auto transition = CurrentTransition.params.find(i->first);
		if (transition != CurrentTransition.params.end() && transition->second.time != -1)
			val = transition->second.target;
		else
			val = ini_param_value(i->first);

		preset->mSavedParams[i->first] = val;
		params[i->first].Save(val);
	}

	for (auto j = preset->mOverrideVars.begin(); j != preset->mOverrideVars.end(); ++j) {
		auto transition = CurrentTransition.vars.find(j->first);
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
		auto j = preset->mOverrideParams.find(i->first);
		if (j != preset->mOverrideParams.end()) {
			if (!i->second.Restore(&preset->mSavedParams[i->first])) {
				LogDebugMessage("removed ini param %c%.0i save area\n", i->first.chr(), i->first.idx);
				next = params.erase(i);
			}
		}
	}

	for (auto next = begin(vars), k = next; k != end(vars); k = next) {
		++next;
		auto l = preset->mOverrideVars.find(k->first);
		if (l != preset->mOverrideVars.end()) {
			if (!k->second.Restore(&preset->mSavedVars[k->first])) {
				LogDebugMessage("removed var %S save area\n", k->first->name.c_str());
				next = vars.erase(k);
			}
		}
	}
}

}
