#include "SoundOperand.h"
#include "D3D11ParseEnvironment.h"
#include "../../../Script/Commands/SoundOperandParse.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"
#include "Core/Logging/log.h"
#include "../util.h"

namespace {

using xxmi::SoundProperty;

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
	xxmi::ParsedSoundOperand parsed;

	if (!xxmi::ParseSoundOperand(xxmi::d3d11::GetD3D11ParseEnvironment(), token, context.ini_namespace, &parsed))
		return nullptr;

	return std::make_shared<SoundOperand>(static_cast<SoundEngine::Section *>(parsed.sound), parsed.property);
}
