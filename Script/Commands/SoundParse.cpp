#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Script/Commands/CommandSpecs.h"
#include "Script/Commands/TargetParse.h"
#include "Common/EnumName.h"

using std::wstring;

namespace xxmi {

BackendObject *FindSoundByName(ParseEnvironment &environment, const wstring &name, const wstring *ini_namespace)
{
	return FindBySectionName(environment, name, ini_namespace, nullptr,
			[&environment](const wstring &candidate) { return environment.FindSound(candidate); });
}

namespace {

BackendObject *FindSoundOrWarn(ParseEnvironment &environment, const wstring &name, const wstring *ini_namespace,
		const wchar_t *section, const wchar_t *key)
{
	BackendObject *sound = FindSoundByName(environment, name, ini_namespace);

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

	// In both phases the sound would play twice:
	return AddCommandToList(environment, factory.CreatePlaySound(std::move(spec)), PreListDefault(lists), section, key, &value);
}

bool ParseStopSoundCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	StopSoundSpec spec;

	spec.sound = FindSoundOrWarn(environment, value, ini_namespace, section, key);
	if (!spec.sound)
		return false;

	return AddCommandToList(environment, factory.CreateStopSound(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}

namespace xxmi {

namespace {

const EnumName_t<const wchar_t *, SoundProperty> SoundPropertyNames[] = {
	{L"position", SoundProperty::POSITION},
	{L"length", SoundProperty::LENGTH},
	{L"playing", SoundProperty::PLAYING},
	{L"status", SoundProperty::STATUS},
	{L"speed", SoundProperty::SPEED},
	{L"volume", SoundProperty::VOLUME},
	{nullptr, SoundProperty::INVALID} // End of list marker
};

constexpr size_t kMemberSeparatorLength = 2;

}

bool ParseSoundOperand(ParseEnvironment &environment, const std::wstring &token, const std::wstring *ini_namespace,
		ParsedSoundOperand *out)
{
	const size_t member = token.find(L"->");

	if (member == std::wstring::npos)
		return false;

	BackendObject *sound = FindSoundByName(environment, token.substr(0, member), ini_namespace);
	if (!sound)
		return false;

	const SoundProperty property = core::lookup_enum_val<const wchar_t *, SoundProperty>(SoundPropertyNames,
			token.c_str() + member + kMemberSeparatorLength, SoundProperty::INVALID);
	if (property == SoundProperty::INVALID)
		return false;

	out->sound = sound;
	out->property = property;

	return true;
}

std::optional<core::SoundRange> SettableSoundRange(const SoundProperty property)
{
	if (property == SoundProperty::SPEED)
		return core::sound_speed_range;

	if (property == SoundProperty::VOLUME)
		return core::sound_volume_range;

	return std::nullopt;
}

}
