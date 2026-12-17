#pragma once

#include <map>

#include "OverrideTypes.h"

namespace xxmi {

class Override;

// This struct + class provides a global save for each of the overridable parameters.
// It is used to ensure that the final value restored matches the original value,
// after all toggle and hold type bindings are released.
// The local saves in each individual override do not guarantee this.
class OverrideGlobalSaveParam
{
private:
	float save;
	int refcount;
public:
	OverrideGlobalSaveParam();

	float Reset();
	void Save(float val);
	int Restore(float *val);
};

class OverrideGlobalSave
{
public:
	std::map<OverrideParam, OverrideGlobalSaveParam> params;
	std::map<ScriptVariable*, OverrideGlobalSaveParam> vars;

	void Reset();
	void Save(Override *preset);
	void Restore(Override *preset);
};

extern OverrideGlobalSave OverrideSave;

}
