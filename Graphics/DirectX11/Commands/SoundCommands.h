#pragma once

#include <string>
#include "Script/Commands/TargetSpecs.h"
#include "Core/Expressions/Expressions.h"
#include "Script/Commands/CommandSpecs.h"
#include "Graphics/DirectX11/Commands/CommandList.h"

namespace SoundEngine { class SoundSection; }

// The parse environment's view of a sound: the section stored under the exact key, and whether it overlaps.
xxmi::BackendObject *FindSoundByKey(const std::wstring &key);
bool SoundOverlaps(const xxmi::BackendObject &sound);

// SoundFoo->Position, and the other properties a [Sound*] answers for.


// The section is resolved here, so that reading one is no more than a call.
std::shared_ptr<xxmi::OperandNode> ResolveSoundOperand(const std::wstring &token, const xxmi::OperandLookupScope &context);

// play = SoundFoo, or play = SoundFoo, <expression> to begin that many milliseconds in.


std::unique_ptr<xxmi::ScriptCommand> MakePlaySoundCommand(xxmi::PlaySoundSpec &&spec);

// stop = SoundFoo


std::unique_ptr<xxmi::ScriptCommand> MakeStopSoundCommand(xxmi::StopSoundSpec &&spec);

// SoundFoo->Volume = <expression>, and Speed the same way.
std::unique_ptr<xxmi::ScriptCommand> MakeSetSoundPropertyCommand(xxmi::SetSoundPropertySpec &&spec);
