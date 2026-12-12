#pragma once

#include "../../../Core/Runtime/ScriptProgram.h"

// Lets globals.h and D3D11Context.h hold command lists without CommandList.h.
using CommandList = xxmi::ScriptProgram;
