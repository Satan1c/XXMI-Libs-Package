#include "PlaySoundCommand.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"

// A [Sound*] with overlap starts a voice of its own each time;
// one without restarts the single voice it owns.
// It never touches D3D11, so it runs without flushing the pending binds,
// and it takes the engine's lock inside Section::Play() on whichever thread runs the list.
class PlaySoundCommand : public CommandListCommand {
public:
	SoundEngine::Section *sound = nullptr;
	// Empty unless the line gave a start offset:
	std::unique_ptr<xxmi::Expression> start_ms = nullptr;

	void run(xxmi::ExecutionContext &context) override;
};

void PlaySoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLogLine(ini_line);

	sound->Play(start_ms ? (double)start_ms->evaluate(context) : 0.0);
}

std::unique_ptr<xxmi::ScriptCommand> MakePlaySoundCommand(xxmi::PlaySoundSpec &&spec)
{
	auto operation = std::make_unique<PlaySoundCommand>();

	operation->sound = static_cast<SoundEngine::Section *>(spec.sound);
	operation->start_ms = std::move(spec.start_ms);

	return operation;
}
