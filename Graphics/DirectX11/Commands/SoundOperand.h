#pragma once

// SoundFoo->Position, and the other properties a [Sound*] answers for.

#include "../../../Core/Expressions/OperandRegistry.h"

// The section is resolved here, so that reading one is no more than a call.
std::shared_ptr<xxmi::OperandNode> ResolveSoundOperand(const std::wstring &token, const xxmi::OperandContext &context);
