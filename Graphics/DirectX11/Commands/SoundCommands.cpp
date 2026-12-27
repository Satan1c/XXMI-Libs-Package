#include "Graphics/DirectX11/Commands/SoundCommands.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Platform/Windows/Sound/SoundEngine.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Script/Commands/TargetParse.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/util.h"
#include <atomic>
#include <optional>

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

// The one place that turns the target of a line into sounds:
// the section it names, or what its pool element or range holds.
class SoundTarget {
public:
	explicit SoundTarget(xxmi::ParsedSoundTarget &&parsed) :
		named(static_cast<SoundEngine::SoundSection *>(parsed.sound)), is_range(parsed.NamesRange())
	{
		// Loaded with the config, so that the first play does not have to wait.
		if (named)
			named->Preload();
		else
			element.Adopt(std::move(*parsed.element));
	}

	// Null when the element holds no sound. Only an element needs the state.
	SoundEngine::SoundSection *Resolve(xxmi::ExecutionContext *context)
	{
		if (named)
			return named;

		return static_cast<SoundEngine::SoundSection *>(element.GetPoolSound(&as_d3d11_state(*context)));
	}

	// For the lines that also take a range: every sound the target holds, none of them null and none twice.
	template <typename Use>
	void ForEach(xxmi::ExecutionContext *context, Use use)
	{
		if (is_range) {
			for (xxmi::BackendObject *sound : element.GetPoolRangeSounds(&as_d3d11_state(*context)))
				use(static_cast<SoundEngine::SoundSection *>(sound));
		} else if (SoundEngine::SoundSection *sound = Resolve(context)) {
			use(sound);
		}
	}

	bool NamesSection() const { return named; }

private:
	SoundEngine::SoundSection *named;
	bool is_range;
	ResourceCopyTarget element;
};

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

// Reads the engine under its own lock, so a named sound needs no command list state.
class SoundOperand final : public xxmi::OperandNode {
public:
	explicit SoundOperand(xxmi::ParsedSoundOperand &&parsed) : target(std::move(parsed.target)), property(parsed.property) {}

	float evaluate(xxmi::ExecutionContext *context) override
	{
		SoundEngine::SoundSection *sound = target.Resolve(context);

		return sound ? read_sound_property(sound, property) : 0.0f;
	}

	bool allowed_outside_command_list() const override { return target.NamesSection(); }

private:
	SoundTarget target;
	SoundProperty property;
};

}

std::shared_ptr<xxmi::OperandNode> ResolveSoundOperand(const std::wstring &token, const xxmi::OperandLookupScope &context)
{
	xxmi::ParsedSoundOperand parsed;

	if (!xxmi::ParseSoundOperand(xxmi::d3d11::GetD3D11ParseEnvironment(), token, context.ini_namespace, context.scope, &parsed))
		return nullptr;

	// The expression parser says why.
	if (parsed.target.NamesRange())
		return nullptr;

	return std::make_shared<SoundOperand>(std::move(parsed));
}

// A [Sound*] with overlap starts a voice of its own each time;
// one without restarts the single voice it owns.
// It never touches D3D11, so it runs without flushing the pending binds,
// and it takes the engine's lock inside SoundSection::Play() on whichever thread runs the list.
class PlaySoundCommand : public CommandListCommand {
public:
	explicit PlaySoundCommand(xxmi::PlaySoundSpec &&spec) : target(std::move(spec.target)), start_ms(std::move(spec.start_ms)) {}

	void run(xxmi::ExecutionContext &context) override;

private:
	SoundTarget target;
	// Empty unless the line gave a start offset:
	std::unique_ptr<xxmi::Expression> start_ms;
};

void PlaySoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	SoundEngine::SoundSection *sound = target.Resolve(&context);
	if (!sound)
		return;

	sound->Play(start_ms ? static_cast<double>(start_ms->evaluate(context)) : 0.0);
}

std::unique_ptr<xxmi::ScriptCommand> MakePlaySoundCommand(xxmi::PlaySoundSpec &&spec)
{
	return std::make_unique<PlaySoundCommand>(std::move(spec));
}

// A section that overlaps only drops the plays that wait for its file: each one that has started belongs to the engine.
// Like play, it takes the engine's lock inside SoundSection::Stop() on whichever thread runs the list.
class StopSoundCommand : public CommandListCommand {
public:
	explicit StopSoundCommand(xxmi::StopSoundSpec &&spec) : target(std::move(spec.target)) {}

	void run(xxmi::ExecutionContext &context) override;

private:
	SoundTarget target;
};

void StopSoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	target.ForEach(&context, [](SoundEngine::SoundSection *sound) { sound->Stop(); });
}

std::unique_ptr<xxmi::ScriptCommand> MakeStopSoundCommand(xxmi::StopSoundSpec &&spec)
{
	return std::make_unique<StopSoundCommand>(std::move(spec));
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
	explicit SetSoundPropertyCommand(xxmi::SetSoundPropertySpec &&spec) :
		target(std::move(spec.target)),
		property(spec.property),
		range(xxmi::SettableSoundRange(spec.property).value()),
		value(std::move(spec.value)),
		compound_operator(std::move(spec.compound_operator))
	{
	}

	void run(xxmi::ExecutionContext &context) override;

private:
	SoundTarget target;
	SoundProperty property;
	xxmi::core::SoundRange range;
	std::unique_ptr<xxmi::Expression> value;
	std::shared_ptr<xxmi::OperatorNode> compound_operator;
	std::atomic<bool> rejection_logged = false;

	void Set(SoundEngine::SoundSection *sound, float operand);
	void LogRejectionOnce(float wanted, float used);
};

void SetSoundPropertyCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLog((ini_line + L"\n").c_str());

	std::optional<float> operand;

	target.ForEach(&context, [&](SoundEngine::SoundSection *sound) {
		if (!operand)
			operand = value->evaluate(context);

		Set(sound, *operand);
	});
}

void SetSoundPropertyCommand::Set(SoundEngine::SoundSection *sound, const float operand)
{
	const float current = read_sound_property(sound, property);
	const float wanted = compound_operator ? compound_operator->combine(current, operand) : operand;

	const xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(wanted, current, range.low, range.high);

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
	return std::make_unique<SetSoundPropertyCommand>(std::move(spec));
}
