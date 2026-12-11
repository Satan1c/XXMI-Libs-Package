#pragma once

#include <DirectXMath.h>
#include <d3d11_1.h>
#include <vector>

#include "../util.h"
#include "../../../Platform/Windows/input.h"
#include "../D3D11Device.h"

enum class KeyOverrideType {
	INVALID = -1,
	ACTIVATE,
	HOLD,
	TOGGLE,
	CYCLE,
};
static EnumName_t<const wchar_t *, KeyOverrideType> KeyOverrideTypeNames[] = {
	{L"activate", KeyOverrideType::ACTIVATE},
	{L"hold", KeyOverrideType::HOLD},
	{L"toggle", KeyOverrideType::TOGGLE},
	{L"cycle", KeyOverrideType::CYCLE},
	{NULL, KeyOverrideType::INVALID} // End of list marker
};

enum class TransitionType {
	INVALID = -1,
	LINEAR,
	COSINE,
};
static EnumName_t<const char *, TransitionType> TransitionTypeNames[] = {
	{"linear", TransitionType::LINEAR},
	{"cosine", TransitionType::COSINE},
	{NULL, TransitionType::INVALID} // End of list marker
};

// The param-slot model moved to Core/IniParam.h (IniParamRef); the alias and
// the helpers below keep the Override call sites unchanged. The flat slot is
// idx*4 + component, matching XMFLOAT4 ordering, so
// G->config.iniParams[idx].*component == ini_param_value(param, G->config.iniParams.data()).
using OverrideParam = xxmi::core::IniParamRef;

// Parses an IniParam name straight into the Core model:
static inline bool ParseIniParamName(const wchar_t *name, OverrideParam *out)
{
	return xxmi::core::ParseIniParamName(name, out);
}

// Reads the param's float through the flat slot (reinterprets the
// XMFLOAT4-contiguous storage):
inline float ini_param_value(const OverrideParam &param, const DirectX::XMFLOAT4 *storage)
{
	return reinterpret_cast<const float*>(storage)[param.slot()];
}
inline float *ini_param_value(const OverrideParam &param, DirectX::XMFLOAT4 *storage)
{
	return reinterpret_cast<float*>(storage)[param.slot()];
}
typedef std::map<OverrideParam, float> OverrideParams;
typedef std::map<CommandListVariable*, float> OverrideVars;

class OverrideBase
{
public:
	virtual void ParseIniSection(LPCWSTR section) = 0;
};

class Override : public virtual OverrideBase
{
private:
	int transition, release_transition;
	TransitionType transition_type, release_transition_type;

	bool is_conditional;
	CommandListExpression condition;

	CommandList activate_command_list;
	CommandList deactivate_command_list;

protected:
	bool active;

public:
	OverrideParams mOverrideParams;
	OverrideVars mOverrideVars;

	OverrideParams mSavedParams;
	OverrideVars mSavedVars;

	Override();
	Override(OverrideParams *params, OverrideVars *vars, int transition, int release_transition,
		 TransitionType transition_type,
		 TransitionType release_transition_type,
		 bool is_conditional, CommandListExpression condition,
		 CommandList activate_command_list, CommandList deactivate_command_list) :
		transition(transition),
		release_transition(release_transition),
		transition_type(transition_type),
		release_transition_type(release_transition_type),
		is_conditional(is_conditional),
		condition(condition),
		activate_command_list(activate_command_list),
		deactivate_command_list(deactivate_command_list)
	{
		mOverrideParams = *params;
		mOverrideVars = *vars;
	}

	void ParseIniSection(LPCWSTR section) override;

	void Activate(xxmi::d3d11::D3D11Device *device, bool override_has_deactivate_condition);
	void Deactivate(xxmi::d3d11::D3D11Device *device);
	void Toggle(xxmi::d3d11::D3D11Device *device);
	bool MatchesCurrent(xxmi::d3d11::D3D11Device *device);
};

class KeyOverrideBase : public virtual OverrideBase, public InputListener
{
};

#pragma warning(suppress : 4250) // Suppress ParseIniSection inheritance via dominance warning
class KeyOverride : public KeyOverrideBase, public Override
{
private:
	KeyOverrideType type;

public:
	KeyOverride(KeyOverrideType type) :
		Override(),
		type(type)
	{}
	KeyOverride(KeyOverrideType type, OverrideParams *params, OverrideVars *vars,
			int transition, int release_transition,
			TransitionType transition_type,
			TransitionType release_transition_type,
			bool is_conditional, CommandListExpression condition,
			CommandList activate_command_list, CommandList deactivate_command_list) :
		Override(params, vars,
				transition, release_transition,
				transition_type, release_transition_type,
				is_conditional, condition,
				activate_command_list, deactivate_command_list),
		type(type)
	{}

	void DownEvent(xxmi::d3d11::D3D11Device *device);
	void UpEvent(xxmi::d3d11::D3D11Device *device);
#pragma warning(suppress : 4250) // Suppress ParseIniSection inheritance via dominance warning
};

class KeyOverrideCycle : public KeyOverrideBase
{
private:
	std::vector<class KeyOverride> presets;
	int current;
	bool wrap;
	bool smart;
public:
	KeyOverrideCycle() :
		current(-1),
		wrap(true),
		smart(true)
	{}

	void ParseIniSection(LPCWSTR section) override;
	void DownEvent(xxmi::d3d11::D3D11Device *device);
	void BackEvent(xxmi::d3d11::D3D11Device *device);
	void UpdateCurrent(xxmi::d3d11::D3D11Device *device);
};

class KeyOverrideCycleBack : public InputListener
{
	shared_ptr<KeyOverrideCycle> cycle;
public:
	KeyOverrideCycleBack(shared_ptr<KeyOverrideCycle> cycle) :
		cycle(cycle)
	{}

	void DownEvent(xxmi::d3d11::D3D11Device *device);
};

class PresetOverride : public Override
{
private:
	bool triggered;
	bool excluded;
	unordered_set<CommandListCommand*> triggers_this_frame;

public:
	PresetOverride() :
		Override(),
		triggered(false),
		excluded(false),
		unique_triggers_required(0)
	{}

	void Trigger(CommandListCommand *triggered_from);
	void Exclude();
	void Update(xxmi::d3d11::D3D11Device *device);

	unsigned unique_triggers_required;
};

// Sorted map so that if multiple presets affect the same thing the results
// will be consistent:
typedef std::map<std::wstring, class PresetOverride> PresetOverrideMap;
extern PresetOverrideMap presetOverrides;

struct OverrideTransitionParam
{
	float start;
	float target;
	ULONGLONG activation_time;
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
	std::map<CommandListVariable*, OverrideTransitionParam> vars;

	void ScheduleTransition(xxmi::d3d11::D3D11Device *wrapper,
			OverrideParams *targets, OverrideVars *vars,
			int time, TransitionType transition_type);
	void UpdatePresets(xxmi::d3d11::D3D11Device *wrapper);
	void UpdateTransitions(xxmi::d3d11::D3D11Device *wrapper);
	void Stop();
};

// This struct + class provides a global save for each of the overridable
// parameters. It is used to ensure that after all toggle and hold type
// bindings are released that the final value that is restored matches the
// original value. The local saves in each individual override do not guarantee
// this.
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
	std::map<CommandListVariable*, OverrideGlobalSaveParam> vars;

	void Reset(xxmi::d3d11::D3D11Device* wrapper);
	void Save(xxmi::d3d11::D3D11Device *wrapper, Override *preset);
	void Restore(Override *preset);
};

// We only use a single transition instance to simplify the edge cases and
// answer what happens when we have overlapping transitions - there can only be
// one active transition for each parameter.
extern OverrideTransition CurrentTransition;
extern OverrideGlobalSave OverrideSave;
