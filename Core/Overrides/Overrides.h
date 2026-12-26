#pragma once

#include <map>
#include "Common/EnumName.h"
#include "Core/Values.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/Variables/Variables.h"
#include <cfloat>
#include <cstdint>
#include <vector>
#include "Core/Expressions/Expressions.h"
#include <memory>
#include <utility>
#include "Core/Input/InputActions.h"
#include <string>
#include <unordered_set>
#include <unordered_map>
#include "Core/FilterMatch.h"
#include "Core/FuzzyMatch.h"

namespace xxmi {

enum class KeyOverrideType {
	INVALID = -1,
	ACTIVATE,
	HOLD,
	TOGGLE,
	CYCLE,
};
static constexpr EnumName_t<const wchar_t *, KeyOverrideType> KeyOverrideTypeNames[] = {
	{.name = L"activate", .val = KeyOverrideType::ACTIVATE},
	{.name = L"hold", .val = KeyOverrideType::HOLD},
	{.name = L"toggle", .val = KeyOverrideType::TOGGLE},
	{.name = L"cycle", .val = KeyOverrideType::CYCLE},
	{.name = nullptr, .val = KeyOverrideType::INVALID} // End of list marker
};

enum class TransitionType {
	INVALID = -1,
	LINEAR,
	COSINE,
};
static constexpr EnumName_t<const char *, TransitionType> TransitionTypeNames[] = {
	{.name = "linear", .val = TransitionType::LINEAR},
	{.name = "cosine", .val = TransitionType::COSINE},
	{.name = nullptr, .val = TransitionType::INVALID} // End of list marker
};

// The flat slot is idx*4 + component,
// matching the XMFLOAT4 ordering of the backend's ini param storage.
using OverrideParam = core::IniParamRef;

inline float &ini_param_value(const OverrideParam &param)
{
	return *IniParamSlot(param.slot());
}

typedef std::map<OverrideParam, float> OverrideParams;
typedef std::map<ScriptVariable*, float> OverrideVars;

}

namespace xxmi {

class Override;

// This struct + class provides a global save for each of the overridable parameters.
// It is used to ensure that the final value restored matches the original value,
// after all toggle and hold type bindings are released.
// The local saves in each individual override do not guarantee this.
class OverrideGlobalSaveParam
{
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

	// The activation and its deactivation are one pre/post pair, however far apart the key events are:
	PreSkips pre_skips;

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

	// Returns false when the condition blocks the activation.
	// Without a deactivate condition the run lasts until the post list has run.
	bool Activate(bool override_has_deactivate_condition, const CommandRun &run = nullptr);
	void Deactivate();
	void Toggle();
	bool MatchesCurrent();
	[[nodiscard]] bool SetsValues() const { return !mOverrideParams.empty() || !mOverrideVars.empty(); }

protected:
	bool active;

private:
	bool ConditionBlocks() const;
};

struct PendingPostRun {
	ScriptProgram *program;
	PreSkips *pre_skips;
	CommandRun run;
};

// The post lists of type=activate / cycle overrides,
// run after the next UpdateTransitions() so that they see the newly set values.
extern std::vector<PendingPostRun> pending_post_command_lists;

}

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
			const bool is_conditional, ExpressionNodePtr condition,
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
	// Moves to the nearest value in the direction (1 or -1) whose condition is true, if there is one.
	void Step(int direction);

	std::vector<KeyOverride> presets;
	int current = -1;
};

class KeyOverrideCycleBack : public InputListener {
public:
	explicit KeyOverrideCycleBack(std::shared_ptr<KeyOverrideCycle> cycle) :
		cycle(std::move(cycle))
	{}

	void DownEvent() override;
	InputListener &CommandOwner() override { return *cycle; }

private:
	std::shared_ptr<KeyOverrideCycle> cycle;
};

}

namespace xxmi {

class PresetOverride : public Override {
public:
	PresetOverride() :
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

enum class DepthBufferFilter {
	INVALID = -1,
	NONE,
	DEPTH_ACTIVE,
	DEPTH_INACTIVE,
};
static constexpr xxmi::EnumName_t<const wchar_t *, DepthBufferFilter> DepthBufferFilterNames[] = {
	{L"none", DepthBufferFilter::NONE},
	{L"depth_active", DepthBufferFilter::DEPTH_ACTIVE},
	{L"depth_inactive", DepthBufferFilter::DEPTH_INACTIVE},
	{nullptr, DepthBufferFilter::INVALID} // End of list marker
};

struct ShaderOverride {
	std::wstring first_ini_section;
	DepthBufferFilter depth_filter;
	char model[20]; // More than long enough for even ps_4_0_level_9_0
	int allow_duplicate_hashes;
	float filter_index, backup_filter_index;

	xxmi::ScriptProgram command_list;
	xxmi::ScriptProgram post_command_list;

	ShaderOverride() :
		depth_filter(DepthBufferFilter::NONE),
		allow_duplicate_hashes(1),
		filter_index(FLT_MAX),
		backup_filter_index(FLT_MAX)
	{
		model[0] = '\0';
	}
};
typedef std::unordered_map<std::uint64_t, struct ShaderOverride> ShaderOverrideMap;

struct TextureOverride : xxmi::core::DrawCallMatch {
	std::wstring ini_section;
	int format;
	int width;
	int height;
	float width_multiply;
	float height_multiply;
	int override_byte_width;
	int override_num_elements;
	std::vector<int> iterations;
	bool expand_region_copy;
	bool deny_cpu_read;
	float filter_index;
	float backup_filter_index;

	bool has_match_priority;
	int priority;

	xxmi::ScriptProgram command_list;
	xxmi::ScriptProgram post_command_list;

	TextureOverride() :
		format(-1),
		width(-1),
		height(-1),
		width_multiply(1.0),
		height_multiply(1.0),
		override_byte_width(-1),
		override_num_elements(-1),
		expand_region_copy(false),
		deny_cpu_read(false),
		filter_index(FLT_MAX),
		has_match_priority(false),
		priority(0)
	{}
};

// The highest priority override must be processed last so it takes precedence,
// for texture create time overrides and for texture filtering alike.
// Equal priorities fall back to the ini section name for consistent results.
inline bool TextureOverrideLess(const TextureOverride &lhs, const TextureOverride &rhs)
{
	if (lhs.priority != rhs.priority)
		return lhs.priority < rhs.priority;
	return lhs.ini_section < rhs.ini_section;
}

// The TextureOverrideList will be sorted because we want multiple [TextureOverrides] that share the same hash
// (differentiated by draw context matching) to always be processed in the same order for consistent results.
// We can't use a std::set to enforce this ordering,
// as that makes the TextureOverrides const, but there are a few places we modify it.
// Instead, we will sort it in the ini parser when we create the list.
typedef std::vector<struct TextureOverride> TextureOverrideList;
typedef std::unordered_map<uint32_t, TextureOverrideList> TextureOverrideMap;
