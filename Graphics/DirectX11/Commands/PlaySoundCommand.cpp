#include "PlaySoundCommand.h"
#include "SoundLookup.h"
#include "../Sound/SoundEngine.h"

// A [Sound*] with overlap starts a voice of its own each time;
// one without restarts the single voice it owns.
// It never touches D3D11, so it runs without flushing the pending binds,
// and it takes the engine's lock inside Section::Play() on whichever thread runs the list.
class PlaySoundCommand : public CommandListCommand {
public:
	SoundEngine::Section *sound = nullptr;
	// Empty unless the line gave a start offset:
	std::unique_ptr<CommandListExpression> start_ms = nullptr;

	void run(xxmi::ExecutionContext &context) override;
};

void PlaySoundCommand::run(xxmi::ExecutionContext &context)
{
	context.ScriptLogLine(ini_line);

	sound->Play(start_ms ? (double)start_ms->evaluate(context) : 0.0);
}

// play = SoundFoo
// play = SoundFoo, <expression>   - begin that many milliseconds in
CommandListCommand* ParsePlaySound(const wchar_t *section, const wchar_t *key, wstring *val,
		const wstring *ini_namespace, CommandListScope *scope)
{
	CommandArgumentReader args(L"play", *val, section, ini_namespace, scope);

	wstring name;

	if (!args.GetToken(&name)) {
		args.Fail();
		return nullptr;
	}

	SoundEngine::Section *sound = FindSound(&name, ini_namespace, section, key);
	if (!sound)
		return nullptr;

	auto operation = std::make_unique<PlaySoundCommand>();

	// No comma means no offset,
	// and a missing separator is only an error once something follows the name:
	if (args.ConsumeSeparator(SeparatorMode::Comma)) {
		if (!args.GetExpression(&operation->start_ms))
			return nullptr; // The expression parser said what was wrong with it.

		// A one shot is submitted whole, so there is nowhere to start it from:
		if (sound->Overlaps())
			LogOverlayW(LOG_WARNING, L"An overlapping sound cannot be started part way in\n - [%ls] %ls\n",
					section, key);
	}

	if (!args.Finished()) {
		args.Fail();
		return nullptr;
	}

	operation->sound = sound;

	return operation.release();
}
