#include "Graphics/DirectX11/Commands/Override.h"

#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Ini/IniSettings.h"
#include "Platform/Windows/Os/System.h"

#include <strsafe.h>
#include <algorithm>

using xxmi::GetIniSection;
using xxmi::GetIniString;
using xxmi::GetIniStringAndLog;
using xxmi::GetIniInt;
using xxmi::GetIniBool;
using xxmi::GetIniFloat;
using xxmi::GetIniEnumClass;
using xxmi::IniSectionVector;
using xxmi::get_section_namespace;

// A condition that fails to parse is always false:
// without a condition, the key or preset would run every time.
static xxmi::ExpressionNodePtr ParseConditionOrNever(const LPCWSTR section, const wstring &text, const wstring &ini_namespace)
{
	xxmi::ExpressionNodePtr condition;
	wstring lower = text;

	// Expressions are case insensitive:
	std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);

	if (xxmi::ParseOverrideCondition(xxmi::d3d11::GetD3D11ParseEnvironment(), lower, &ini_namespace, &condition))
		return condition;

	LogOverlayW(LOG_WARNING, L"Invalid condition = \"%ls\", so it never runs\n - [%ls] @ [%ls]\n", text.c_str(), section, ini_namespace.c_str());
	return std::make_shared<xxmi::ConstantNode>(0.0f);
}

static wstring ReadSettingOfAnyLength(const LPCWSTR section, const LPCWSTR key)
{
	std::string setting;

	GetIniStringAndLog(section, key, nullptr, &setting);
	return utf8_to_wstring(setting);
}

void ParseOverrideSection(Override &preset, const LPCWSTR section)
{
	IniSectionVector *section_vec = nullptr;
	IniSectionVector::iterator entry;
	CommandListVariable *var = nullptr;
	OverrideParam param;
	float val;
	wstring ini_namespace;

	get_section_namespace(section, &ini_namespace);

	GetIniSection(&section_vec, section);
	for (entry = section_vec->begin(); entry < section_vec->end(); entry++) {
		if (ParseIniParamName(entry->first.c_str(), &param)) {
			val = GetIniFloat(section, entry->first.c_str(), FLT_MAX, nullptr);
			if (val != FLT_MAX) {
				// Reserve space in IniParams for this variable:
				G->config.iniParamsReserved = std::max(G->config.iniParamsReserved, param.idx + 1);

				preset.mOverrideParams[param] = val;
			}
		} else if (entry->first.c_str()[0] == L'$') {
			CommandArgumentReader args(L"preset", entry->first, section, &entry->ini_namespace, nullptr);
			if (!args.GetVariable(var, false))
			{
				args.Fail();
				continue;
			}

			val = GetIniFloat(section, entry->first.c_str(), FLT_MAX, nullptr);
			if (val != FLT_MAX) {
				preset.mOverrideVars[var] = val;
			}
		}
	}

	preset.transition = GetIniInt(section, L"transition", 0, nullptr);
	preset.release_transition = GetIniInt(section, L"release_transition", 0, nullptr);

	preset.transition_type = GetIniEnumClass(section, L"transition_type", TransitionType::LINEAR, nullptr, TransitionTypeNames);
	preset.release_transition_type = GetIniEnumClass(section, L"release_transition_type", TransitionType::LINEAR, nullptr, TransitionTypeNames);

	const wstring condition = ReadSettingOfAnyLength(section, L"condition");
	if (!condition.empty()) {
		preset.condition = ParseConditionOrNever(section, condition, ini_namespace);
		preset.is_conditional = true;
	}

	// The keys/presets sections have too much conflicting syntax to be
	// turned into a command list (at least not easily - transitions &
	// cycles are the ones that complicate matters), but we still want to
	// be able to trigger command lists on keys, so we allow for a run
	// command to trigger a command list. Since this run command is a
	// subset of the command list syntax it does not itself make it any
	// harder to turn the entire section into a command list if we wanted
	// to in the future, provided we can deal with the other problems.
	const wstring run = ReadSettingOfAnyLength(section, L"run");
	if (!run.empty()) {
		if (!xxmi::ParseRunCommandListCommand(section, L"run", run, &ini_namespace,
				{nullptr, nullptr, &preset.activate_command_list, &preset.deactivate_command_list}, xxmi::d3d11::GetD3D11ParseEnvironment()))
			LogOverlayW(LOG_WARNING, L"Invalid run=\"%ls\"\n - [%ls] @ [%ls]\n", run.c_str(), section, ini_namespace.c_str());
	}
}

struct KeyOverrideCycleParam
{
	std::string cur;
	std::string buf;
	const char *ptr;

	KeyOverrideCycleParam() :
		ptr(nullptr)
	{}

	bool next()
	{
		const char *t1, *t2;

		if (!ptr)
			ptr = buf.c_str();

		// Done?
		if (!*ptr)
			return false;

		// Skip over whitespace:
		for (; *ptr == ' '; ptr++) {}

		// Mark start of current entry:
		t1 = ptr;

		// Scan until the next comma or end of string:
		ptr = xxmi::FindListItemEnd(ptr);

		// Scan backwards over any trailing whitespace in this entry:
		for (t2 = ptr - 1; t2 >= t1 && *t2 == ' '; t2--) {}

		// If it's a comma advance to the next item:
		if (*ptr == ',')
			ptr++;

		// Extract this entry:
		cur = std::string{t1, static_cast<uintptr_t>(++t2 - t1)};

		return true;
	}

	wstring wide() const
	{
		return utf8_to_wstring(cur);
	}

	void log(const wchar_t *name) const
	{
		if (!cur.empty())
			LogInfoNoNL(" %S=%s", name, cur.c_str());
	}

	float as_float(float def) const
	{
		float val;
		int n;

		n = sscanf_s(cur.c_str(), "%f", &val);
		if (!n || n == EOF) {
			// Blank entry
			return def;
		}
		return val;
	}

	int as_int(int def) const
	{
		int val;
		int n;

		n = sscanf_s(cur.c_str(), "%i", &val);
		if (!n || n == EOF) {
			// Blank entry
			return def;
		}
		return val;
	}

	template <class T1, class T2>
	T2 as_enum(EnumName_t<T1, T2> const *enum_names, T2 def)
	{
		T2 val;

		if (cur.empty()) {
			// Blank entry
			return def;
		}

		val = lookup_enum_val<T1, T2>(enum_names, cur.c_str(), static_cast<T2>(-1));
		if (val == static_cast<T2>(-1)) {
			LogOverlayW(LOG_WARNING, L"Unmatched value \"%ls\"\n", wide().c_str());
			return def;
		}

		return val;
	}

	bool as_expression(const LPCWSTR section, xxmi::ExpressionNodePtr *expression) const
	{
		wstring ini_namespace;

		if (cur.empty()) {
			// Blank entry
			return false;
		}

		get_section_namespace(section, &ini_namespace);

		*expression = ParseConditionOrNever(section, wide(), ini_namespace);
		return true;
	}

	void as_run_command(LPCWSTR section, CommandList *pre_command_list, CommandList *deactivate_command_list) const
	{
		const wstring scur = wide();
		wstring ini_namespace;

		if (cur.empty()) {
			// Blank entry
			return;
		}

		get_section_namespace(section, &ini_namespace);

		if (!xxmi::ParseRunCommandListCommand(section, L"run", scur, &ini_namespace,
				{nullptr, nullptr, pre_command_list, deactivate_command_list}, xxmi::d3d11::GetD3D11ParseEnvironment()))
			LogOverlayW(LOG_WARNING, L"Invalid run=\"%ls\"\n - [%ls] @ [%ls]\n", wide().c_str(), section, ini_namespace.c_str());
	}
};

void ParseKeyOverrideCycleSection(KeyOverrideCycle &cycle, const LPCWSTR section)
{
	std::map<OverrideParam, struct KeyOverrideCycleParam> param_bufs;
	std::map<OverrideParam, struct KeyOverrideCycleParam>::iterator j;
	std::map<CommandListVariable*, struct KeyOverrideCycleParam> var_bufs;
	std::map<CommandListVariable*, struct KeyOverrideCycleParam>::iterator k;
	struct KeyOverrideCycleParam transition, release_transition;
	struct KeyOverrideCycleParam transition_type, release_transition_type;
	struct KeyOverrideCycleParam condition;
	struct KeyOverrideCycleParam run;
	bool not_done = true;
	int i;
	wchar_t buf[8];
	OverrideParams params;
	OverrideVars vars;
	bool is_conditional = false;
	xxmi::ExpressionNodePtr condition_expression;
	IniSectionVector *section_vec = nullptr;
	IniSectionVector::iterator entry;
	CommandListVariable *var = nullptr;
	OverrideParam param;
	float val;

	cycle.wrap = GetIniBool(section, L"wrap", true, nullptr);
	cycle.smart = GetIniBool(section, L"smart", true, nullptr);

	GetIniSection(&section_vec, section);
	for (entry = section_vec->begin(); entry < section_vec->end(); entry++) {
		if (ParseIniParamName(entry->first.c_str(), &param)) {
			// Reserve space in IniParams for this variable:
			G->config.iniParamsReserved = std::max(G->config.iniParamsReserved, param.idx + 1);

			GetIniString(section, entry->first.c_str(), 0, &param_bufs[param].buf);
		} else if (entry->first.c_str()[0] == L'$') {
			CommandArgumentReader args(L"key", entry->first, section, &entry->ini_namespace, nullptr);
			if (!args.GetVariable(var, false))
			{
				args.Fail();
				continue;
			}

			GetIniString(section, entry->first.c_str(), 0, &var_bufs[var].buf);
		}
	}

	GetIniString(section, L"transition", 0, &transition.buf);
	GetIniString(section, L"release_transition", 0, &release_transition.buf);
	GetIniString(section, L"transition_type", 0, &transition_type.buf);
	GetIniString(section, L"release_transition_type", 0, &release_transition_type.buf);
	GetIniString(section, L"condition", 0, &condition.buf);
	GetIniString(section, L"run", 0, &run.buf);

	for (i = 1; not_done; i++) {
		not_done = false;

		for (j = param_bufs.begin(); j != param_bufs.end(); j++)
			not_done = j->second.next() || not_done;

		for (k = var_bufs.begin(); k != var_bufs.end(); k++)
			not_done = k->second.next() || not_done;

		not_done = transition.next() || not_done;
		not_done = release_transition.next() || not_done;
		not_done = transition_type.next() || not_done;
		not_done = release_transition_type.next() || not_done;
		const bool new_condition = condition.next();
		not_done = new_condition || not_done;
		not_done = run.next() || not_done;

		if (!not_done)
			break;

		LogInfoNoNL("  Cycle %i:", i);
		params.clear();
		for (j = param_bufs.begin(); j != param_bufs.end(); j++) {
			val = j->second.as_float(FLT_MAX);
			if (val != FLT_MAX) {
				StringCchPrintf(buf, 8, L"%c%.0i", j->first.chr(), j->first.idx);
				j->second.log(buf);
				params[j->first] = val;
			}
		}
		vars.clear();
		for (k = var_bufs.begin(); k != var_bufs.end(); k++) {
			val = k->second.as_float(FLT_MAX);
			if (val != FLT_MAX) {
				k->second.log(k->first->name.c_str());
				vars[k->first] = val;
			}
		}

		// The last condition repeats for the values after it.
		// They share its expression, which tells the cycle that it is one condition:
		if (new_condition)
			is_conditional = condition.as_expression(section, &condition_expression);

		// New for each value, or a value would also run the lists of the values before it:
		CommandList activate_command_list, deactivate_command_list;
		run.as_run_command(section, &activate_command_list, &deactivate_command_list);

		transition.log(L"transition");
		release_transition.log(L"release_transition");
		transition_type.log(L"transition_type");
		release_transition_type.log(L"release_transition_type");
		condition.log(L"condition");
		run.log(L"run");
		LogInfo("\n");

		cycle.AddPreset(KeyOverride(KeyOverrideType::CYCLE, &params, &vars,
			transition.as_int(0), release_transition.as_int(0),
			transition_type.as_enum<const char *, TransitionType>(TransitionTypeNames, TransitionType::LINEAR),
			release_transition_type.as_enum<const char *, TransitionType>(TransitionTypeNames, TransitionType::LINEAR),
			is_conditional, condition_expression, activate_command_list, deactivate_command_list));
	}
}
