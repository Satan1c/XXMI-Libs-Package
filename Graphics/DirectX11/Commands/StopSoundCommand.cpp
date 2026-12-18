#include "StopSoundCommand.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"

// Nothing to stop on a section that overlaps, since each of its plays belongs to the engine.
// Like play, it takes the engine's lock inside Section::Stop() on whichever thread runs the list.
class StopSoundCommand : public CommandListCommand {
public:
	SoundEngine::Section *sound = nullptr;

	void run(xxmi::ExecutionContext &context) override;
};

void StopSoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLogLine(ini_line);

	sound->Stop();
}

std::unique_ptr<xxmi::ScriptCommand> MakeStopSoundCommand(xxmi::StopSoundSpec &&spec)
{
	auto operation = std::make_unique<StopSoundCommand>();

	operation->sound = static_cast<SoundEngine::Section *>(spec.sound);

	return operation;
}
