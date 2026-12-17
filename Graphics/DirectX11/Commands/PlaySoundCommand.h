#pragma once

// play = SoundFoo, or play = SoundFoo, <expression> to begin that many milliseconds in.

#include "../../../Script/Commands/SoundSpecs.h"
#include "CommandList.h"

std::unique_ptr<xxmi::ScriptCommand> MakePlaySoundCommand(xxmi::PlaySoundSpec &&spec);
