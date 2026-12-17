#pragma once

// stop = SoundFoo

#include "../../../Script/Commands/SoundSpecs.h"
#include "CommandList.h"

std::unique_ptr<xxmi::ScriptCommand> MakeStopSoundCommand(xxmi::StopSoundSpec &&spec);
