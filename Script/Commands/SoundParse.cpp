#include "SoundParse.h"

#include "ArgumentReader.h"
#include "SectionLookup.h"
#include "SoundSpecs.h"

using std::wstring;

namespace xxmi {

namespace {

BackendObject *FindSoundOrWarn(ParseEnvironment &environment, const wstring &name, const wstring *ini_namespace,
		const wchar_t *section, const wchar_t *key)
{
	BackendObject *sound = FindBySectionName(environment, name, ini_namespace, nullptr,
			[&environment](const wstring &candidate) { return environment.FindSound(candidate); });

	if (!sound)
		environment.Warn(L"Unknown sound \"" + name + L"\"\n - [" + section + L"] " + key + L"\n", false);

	return sound;
}

}

bool ParsePlaySoundCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ArgumentReader args(L"play", value, section, ini_namespace, lists.pre_list->scope, environment);
	PlaySoundSpec spec;
	wstring name;

	if (!args.GetToken(&name))
		return args.Fail();

	spec.sound = FindSoundOrWarn(environment, name, ini_namespace, section, key);
	if (!spec.sound)
		return false;

	// No comma means no offset,
	// and a missing separator is only an error once something follows the name:
	if (args.ConsumeSeparator(SeparatorMode::Comma)) {
		if (!args.GetParsedExpression(&spec.start_ms))
			return false; // The expression parser said what was wrong with it.

		// A one shot is submitted whole, so there is nowhere to start it from:
		if (environment.SoundOverlaps(*spec.sound))
			environment.Warn(wstring(L"An overlapping sound cannot be started part way in\n - [") + section + L"] " + key + L"\n", false);
	}

	if (!args.Finished())
		return args.Fail();

	return AddCommandToList(environment, factory.CreatePlaySound(std::move(spec)), lists, section, key, &value);
}

bool ParseStopSoundCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	StopSoundSpec spec;

	spec.sound = FindSoundOrWarn(environment, value, ini_namespace, section, key);
	if (!spec.sound)
		return false;

	return AddCommandToList(environment, factory.CreateStopSound(std::move(spec)), lists, section, key, &value);
}

}
