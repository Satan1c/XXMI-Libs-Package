#include "SoundOperandParse.h"

#include "../../Graphics/Common/EnumName.h"
#include "SectionLookup.h"

namespace xxmi {

namespace {

const EnumName_t<const wchar_t *, SoundProperty> SoundPropertyNames[] = {
	{L"position", SoundProperty::POSITION},
	{L"length", SoundProperty::LENGTH},
	{L"playing", SoundProperty::PLAYING},
	{L"speed", SoundProperty::SPEED},
	{L"volume", SoundProperty::VOLUME},
	{nullptr, SoundProperty::INVALID} // End of list marker
};

constexpr size_t kMemberSeparatorLength = 2;

}

bool ParseSoundOperand(ParseEnvironment &environment, const std::wstring &token, const std::wstring *ini_namespace,
		ParsedSoundOperand *out)
{
	size_t member = token.find(L"->");

	if (member == std::wstring::npos)
		return false;

	BackendObject *sound = FindBySectionName(environment, token.substr(0, member), ini_namespace, nullptr,
			[&environment](const std::wstring &candidate) { return environment.FindSound(candidate); });
	if (!sound)
		return false;

	SoundProperty property = core::lookup_enum_val<const wchar_t *, SoundProperty>(SoundPropertyNames,
			token.c_str() + member + kMemberSeparatorLength, SoundProperty::INVALID);
	if (property == SoundProperty::INVALID)
		return false;

	out->sound = sound;
	out->property = property;

	return true;
}

}
