#include "StopSoundCommand.h"
#include "SoundLookup.h"
#include "../Sound/SoundEngine.h"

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

CommandListCommand* ParseStopSound(const wchar_t *section, const wchar_t *key, wstring *val,
		const wstring *ini_namespace)
{
	SoundEngine::Section *sound = FindSound(val, ini_namespace, section, key);
	if (!sound)
		return nullptr;

	auto operation = std::make_unique<StopSoundCommand>();
	operation->sound = sound;

	return operation.release();
}
