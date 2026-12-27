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

bool ParseSoundTarget(ParseEnvironment &environment, const wstring &name, const wstring *ini_namespace,
		VariableScope *scope, ParsedSoundTarget *out)
{
	out->sound = FindSoundByName(environment, name, ini_namespace);
	if (out->sound)
		return true;

	return ParsePoolSoundSource(name, ini_namespace, scope, environment, &out->element.emplace());
}

namespace {

bool ParseSoundTargetOrWarn(ParseEnvironment &environment, const wstring &name, const wstring *ini_namespace,
		VariableScope *scope, const wchar_t *section, const wchar_t *key, ParsedSoundTarget *out)
{
	if (ParseSoundTarget(environment, name, ini_namespace, scope, out))
		return true;

	if (!out->element->rejected)
		environment.Warn(L"Unknown sound \"" + name + L"\"\n - [" + section + L"] " + key + L"\n", false);

	return false;
}

void WarnPlayOfRange(ParseEnvironment &environment, const ParsedResourceTarget &range, const wstring *ini_namespace)
{
	const wstring &pool = environment.PoolName(*range.pool);

	WarnLine(environment, ini_namespace, { L"Play starts one sound, not a range of pool ", pool,
			L": name one element, as in Play = ", pool, L"[$i]" });
}

}

bool ParsePlaySoundCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	VariableScope *scope = lists.pre_list->scope;
	ArgumentReader args(L"play", value, section, ini_namespace, scope, environment);
	PlaySoundSpec spec;
	wstring name;

	if (!args.GetToken(&name))
		return args.Fail();

	if (!ParseSoundTargetOrWarn(environment, name, ini_namespace, scope, section, key, &spec.target))
		return false;

	if (spec.target.NamesRange()) {
		WarnPlayOfRange(environment, *spec.target.element, ini_namespace);
		// The line is handled, or the parser would report it as unrecognised too.
		return true;
	}

	// No comma means no offset,
	// and a missing separator is only an error once something follows the name:
	if (args.ConsumeSeparator(SeparatorMode::Comma)) {
		if (!args.GetParsedExpression(&spec.start_ms))
			return false; // The expression parser said what was wrong with it.

		// A one shot is submitted whole, so there is nowhere to start it from:
		if (spec.target.sound && environment.SoundOverlaps(*spec.target.sound))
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

	if (!ParseSoundTargetOrWarn(environment, value, ini_namespace, lists.pre_list->scope, section, key, &spec.target))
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
		VariableScope *scope, ParsedSoundOperand *out)
{
	// The last one: an index or a ->Match(x) before it can hold others.
	const size_t member = token.rfind(L"->");

	if (member == std::wstring::npos)
		return false;

	const SoundProperty property = core::lookup_enum_val<const wchar_t *, SoundProperty>(SoundPropertyNames,
			token.c_str() + member + kMemberSeparatorLength, SoundProperty::INVALID);
	if (property == SoundProperty::INVALID)
		return false;

	if (!ParseSoundTarget(environment, token.substr(0, member), ini_namespace, scope, &out->target))
		return false;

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
