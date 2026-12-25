#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include "Core/Sound/ByteSource.h"
#include "Core/Sound/WavHeader.h"

namespace xxmi::core {

// A crafted file could hold millions of empty chunks, each one a read.
constexpr size_t max_wav_chunks = 1000;

struct WavChunk {
	uint32_t id;
	uint32_t claimed_bytes;
	uint64_t offset; // Of the content
	uint64_t bytes;  // No more than the file holds, whatever the header says
};

// Steps through the chunks of a wav, reading only their headers.
class WavChunkReader {
public:
	explicit WavChunkReader(ByteSource &bytes) : bytes(bytes) {}

	// Empty at the end of the file.
	std::optional<WavChunk> Next();

private:
	ByteSource &bytes;
	uint64_t offset = riff_header_size;
};

}
