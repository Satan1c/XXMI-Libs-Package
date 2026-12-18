#pragma once

#include <string>
#include <vector>

#include "Core/DecompilerSettings.h"

// The goal with this file is too keep it as much C++ as possible.
// So we avoid adding Windows specific stuff if at all possible.

// Let's use these constants instead of hard coded numbers, so that we can use safe versions
// of sprintf_s, sscanf_s, strcpy_s

const int opcodeSize = 128;
const int stringSize = 256;

struct ParseParameters
{
	const void *bytecode;
	// Size of the bytecode buffer in bytes. DecodeDXBC bounds-checks chunk
	// offsets against it; callers that know the length must pass it.
	size_t bytecodeSize;
	const char *asmText;
	size_t asmTextSize;
	bool ZeroOutput;

	//dx9
	int StereoParamsVertexReg;
	int StereoParamsPixelReg;
	//dx9

	DecompilerSettings *G;
};

const std::string DecompileBinaryHLSL(ParseParameters &params, bool &patched, std::string &shaderModel, bool &errorOccurred);
