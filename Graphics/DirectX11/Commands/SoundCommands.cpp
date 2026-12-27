#include "Graphics/DirectX11/Commands/SoundCommands.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Platform/Windows/Sound/SoundEngine.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Script/Commands/TargetParse.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/util.h"
#include <atomic>

xxmi::BackendObject *FindSoundByKey(const std::wstring &key)
{
	return SoundEngine::Find(key);
}

bool SoundOverlaps(const xxmi::BackendObject &sound)
{
	return static_cast<const SoundEngine::SoundSection &>(sound).Overlaps();
}

namespace {

using xxmi::SoundProperty;

// Loads the sound of a line that names it, so that its first play does not have to wait.
SoundEngine::SoundSection *load_named_sound(xxmi::BackendObject *object)
{
	auto *sound = static_cast<SoundEngine::SoundSection *>(object);

	sound->Preload();

	return sound;
}

// A sound that overlaps has no voice of its own to ask,
// so it can say that it is playing but not where it is.
float read_sound_property(SoundEngine::SoundSection *sound, const SoundProperty property)
{
	switch (property) {
		case SoundProperty::POSITION:
			return static_cast<float>(sound->PositionMs());
		case SoundProperty::LENGTH:
			return static_cast<float>(sound->LengthMs());
		case SoundProperty::PLAYING:
			return sound->Playing() ? 1.0f : 0.0f;
		case SoundProperty::STATUS:
			return static_cast<float>(sound->Status());
		case SoundProperty::SPEED:
			return sound->Speed();
		case SoundProperty::VOLUME:
			return sound->Volume();
		case SoundProperty::INVALID:
			break;
	}

	LogOverlay(LOG_DIRE, "BUG: Unhandled sound property %i\n", static_cast<int>(property));

	return 0;
}

// Reads the engine under its own lock, so it needs no command list state.
class SoundOperand final : public xxmi::OperandNode {
public:
	SoundOperand(SoundEngine::SoundSection *sound, const SoundProperty property) : sound(sound), property(property) {}

	float evaluate(xxmi::ExecutionContext *) override { return read_sound_property(sound, property); }

	bool allowed_outside_command_list() const override { return true; }

private:
	SoundEngine::SoundSection *sound;
	SoundProperty property;
};

}

std::shared_ptr<xxmi::OperandNode> ResolveSoundOperand(const std::wstring &token, const xxmi::OperandLookupScope &context)
{
	xxmi::ParsedSoundOperand parsed;

	if (!xxmi::ParseSoundOperand(xxmi::d3d11::GetD3D11ParseEnvironment(), token, context.ini_namespace, &parsed))
		return nullptr;

	return std::make_shared<SoundOperand>(load_named_sound(parsed.sound), parsed.property);
}

// A [Sound*] with overlap starts a voice of its own each time;
// one without restarts the single voice it owns.
// It never touches D3D11, so it runs without flushing the pending binds,
// and it takes the engine's lock inside SoundSection::Play() on whichever thread runs the list.
class PlaySoundCommand : public CommandListCommand {
public:
	SoundEngine::SoundSection *sound = nullptr;
	// Empty unless the line gave a start offset:
	std::unique_ptr<xxmi::Expression> start_ms = nullptr;

	void run(xxmi::ExecutionContext &context) override;
};

void PlaySoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	sound->Play(start_ms ? static_cast<double>(start_ms->evaluate(context)) : 0.0);
}

std::unique_ptr<xxmi::ScriptCommand> MakePlaySoundCommand(xxmi::PlaySoundSpec &&spec)
{
	auto operation = std::make_unique<PlaySoundCommand>();

	operation->sound = load_named_sound(spec.sound);
	operation->start_ms = std::move(spec.start_ms);

	return operation;
}

// Nothing to stop on a section that overlaps, since each of its plays belongs to the engine.
// Like play, it takes the engine's lock inside SoundSection::Stop() on whichever thread runs the list.
class StopSoundCommand : public CommandListCommand {
public:
	SoundEngine::SoundSection *sound = nullptr;

	void run(xxmi::ExecutionContext &context) override;
};

void StopSoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	sound->Stop();
}

std::unique_ptr<xxmi::ScriptCommand> MakeStopSoundCommand(xxmi::StopSoundSpec &&spec)
{
	auto operation = std::make_unique<StopSoundCommand>();

	operation->sound = load_named_sound(spec.sound);

	return operation;
}

// Only the properties that SettableSoundRange gives a range reach the parser's factory call.
static void write_sound_property(SoundEngine::SoundSection *sound, const SoundProperty property, const float value)
{
	if (property == SoundProperty::SPEED)
		sound->SetSpeed(value);
	else
		sound->SetVolume(value);
}

// Like play, it takes the engine's lock inside the section on whichever thread runs the list.
class SetSoundPropertyCommand : public CommandListCommand {
public:
	SoundEngine::SoundSection *sound = nullptr;
	SoundProperty property = SoundProperty::INVALID;
	xxmi::core::SoundRange range = {};
	std::unique_ptr<xxmi::Expression> value;

	void run(xxmi::ExecutionContext &context) override;

private:
	std::atomic<bool> rejection_logged = false;

	void LogRejectionOnce(float wanted, float used);
};

void SetSoundPropertyCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	const float wanted = value->evaluate(context);
	const xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(
			wanted, read_sound_property(sound, property), range.low, range.high);

	if (result.clamp != xxmi::core::SoundClamp::IN_RANGE)
		LogRejectionOnce(wanted, result.value);

	write_sound_property(sound, property, result.value);
}

// The line may run every frame.
void SetSoundPropertyCommand::LogRejectionOnce(const float wanted, const float used)
{
	if (rejection_logged.exchange(true))
		return;

	LogInfoW(L"Sound: %ls: %g is not between %.8g and %.8g, using %.8g\n", ini_line.c_str(), wanted, range.low, range.high, used);
}

std::unique_ptr<xxmi::ScriptCommand> MakeSetSoundPropertyCommand(xxmi::SetSoundPropertySpec &&spec)
{
	auto operation = std::make_unique<SetSoundPropertyCommand>();

	operation->sound = load_named_sound(spec.sound);
	operation->property = spec.property;
	operation->range = xxmi::SettableSoundRange(spec.property).value();
	operation->value = std::move(spec.value);

	return operation;
}
