#include "PresetParse.h"

#include "../Ini/SectionNamespace.h"
#include "OverrideSpecs.h"

namespace xxmi {

namespace {

PresetOverride *FindNamespacedPreset(ParseEnvironment &environment, const std::wstring &name, const std::wstring &ini_namespace)
{
	const wchar_t *prefix = environment.SectionPrefix(name);

	return prefix ? environment.FindPreset(NamespacedSectionNameLower(prefix, ini_namespace, name)) : nullptr;
}

// The "preset" prefix was optional from the start, and each spelling is tried inside the namespace before outside it,
// which is why the lookup does not go through FindBySectionName.
PresetOverride *FindPresetByName(ParseEnvironment &environment, const std::wstring &id, const std::wstring &ini_namespace)
{
	const std::wstring prefixed = L"preset" + id;

	if (PresetOverride *preset = FindNamespacedPreset(environment, prefixed, ini_namespace))
		return preset;

	if (PresetOverride *preset = FindNamespacedPreset(environment, id, ini_namespace))
		return preset;

	if (PresetOverride *preset = environment.FindPreset(prefixed))
		return preset;

	return environment.FindPreset(id);
}

}

bool ParsePresetCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, bool exclude, ParseEnvironment &environment, CommandFactory &factory)
{
	PresetSpec spec;

	spec.preset = FindPresetByName(environment, value, *ini_namespace);
	if (!spec.preset)
		return false;

	spec.exclude = exclude;

	return AddCommandToList(environment, factory.CreatePreset(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
