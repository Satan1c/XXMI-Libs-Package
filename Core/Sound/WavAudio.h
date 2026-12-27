#pragma once

#include "Core/Sound/ByteSource.h"
#include "Core/Sound/WavChunks.h"

namespace xxmi::core {

// Where a wav that is played from memory keeps its format and its samples.
struct WavAudio {
	WavChunk format;
	WavChunk samples;
};

// Reads the chunk headers and the format, but no samples.
// Throws a std::exception for a file that DirectXTK would not take: DescribeWavProblem has the words for a mod author.
WavAudio FindWavAudio(ByteSource &bytes);

}
