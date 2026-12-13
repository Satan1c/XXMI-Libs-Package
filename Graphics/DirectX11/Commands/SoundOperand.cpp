#include "SoundOperand.h"
#include "SoundLookup.h"
#include "../Sound/SoundEngine.h"
#include "../../Common/EnumName.h"
#include "../../Common/log.h"
#include "../util.h"

namespace {

// Both times are in milliseconds, as the offset `play` takes is.
enum class SoundProperty {
	INVALID,
	POSITION,
	LENGTH,
	PLAYING,
	SPEED,
	VOLUME,
};

const EnumName_t<const wchar_t *, SoundProperty> SoundPropertyNames[] = {
	{L"position", SoundProperty::POSITION},
	{L"length", SoundProperty::LENGTH},
	{L"playing", SoundProperty::PLAYING},
	{L"speed", SoundProperty::SPEED},
	{L"volume", SoundProperty::VOLUME},
	{nullptr, SoundProperty::INVALID} // End of list marker
};

// A sound that overlaps has no voice of its own to ask,
// so it can say that it is playing but not where it is.
float read_sound_property(SoundEngine::Section *sound, SoundProperty property)
{
	switch (property) {
		case SoundProperty::POSITION:
			return (float)sound->PositionMs();
		case SoundProperty::LENGTH:
			return (float)sound->LengthMs();
		case SoundProperty::PLAYING:
			return sound->Playing() ? 1.0f : 0.0f;
		case SoundProperty::SPEED:
			return sound->Speed();
		case SoundProperty::VOLUME:
			return sound->Volume();
		case SoundProperty::INVALID:
			break;
	}

	LogOverlay(LOG_DIRE, "BUG: Unhandled sound property %i\n", (int)property);
	return 0;
}

// Reads the engine under its own lock, so it needs no command list state.
class SoundOperand final : public xxmi::OperandNode {
public:
	SoundOperand(SoundEngine::Section *sound, SoundProperty property) : sound(sound), property(property) {}

	float evaluate(xxmi::ExecutionContext *) override { return read_sound_property(sound, property); }

	bool allowed_outside_command_list() const override { return true; }

private:
	SoundEngine::Section *sound;
	SoundProperty property;
};

}

std::shared_ptr<xxmi::OperandNode> ResolveSoundOperand(const std::wstring &token, const xxmi::OperandContext &context)
{
	size_t member = token.find(L"->");

	if (member == std::wstring::npos)
		return nullptr;

	std::wstring name = token.substr(0, member);

	SoundEngine::Section *sound = FindSound(&name, context.ini_namespace);
	if (!sound)
		return nullptr;

	SoundProperty property = lookup_enum_val<const wchar_t*, SoundProperty>(SoundPropertyNames,
		token.c_str() + member + 2, SoundProperty::INVALID);

	if (property == SoundProperty::INVALID)
		return nullptr;

	return std::make_shared<SoundOperand>(sound, property);
}
