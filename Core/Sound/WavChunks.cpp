#include "Core/Sound/WavChunks.h"
#include <algorithm>

namespace xxmi::core {

std::optional<WavChunk> WavChunkReader::Next()
{
	uint8_t header[wav_chunk_header_size];

	if (bytes.ReadAt(offset, header, sizeof(header)) < sizeof(header))
		return std::nullopt;

	const uint32_t size = read32(header + 4);

	offset += sizeof(header);
	const WavChunk chunk = {
		.id = read32(header),
		.claimed_bytes = size,
		.offset = offset,
		.bytes = std::min<uint64_t>(size, bytes.Size() - offset),
	};

	offset += static_cast<uint64_t>(size) + (size & 1);

	return chunk;
}

}
