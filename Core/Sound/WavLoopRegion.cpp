#include "Core/Sound/WavLoopRegion.h"
#include <algorithm>
#include <optional>
#include <vector>
#include "Core/Sound/WavChunks.h"
#include "Core/Sound/WavHeader.h"

namespace xxmi::core {

namespace {

constexpr uint32_t max_wav_loops = 1000;

constexpr uint32_t loop_type_forward = 0;
constexpr uint32_t loop_type_release = 1; // In wsmp only: 1 alternates in smpl

// Both chunks are a header that counts the loops, and then the loops,
// which begin with the same fields: <size or cue point> <type> <begin> <length or last>
constexpr size_t loop_fields_size = 16;

constexpr size_t wsmp_header_size = 20;
constexpr size_t wsmp_loop_count_offset = 16;
constexpr size_t wsmp_loop_size = 16;

constexpr size_t smpl_header_size = 36;
constexpr size_t smpl_loop_count_offset = 28;
constexpr size_t smpl_loop_size = 24;

struct WavLoop {
	uint32_t type;
	uint32_t begin;
	uint32_t length_or_last;
};

struct LoopTable {
	uint64_t begin; // In the chunk
	uint32_t loops;
	size_t loop_size;
};

struct LoopChunks {
	std::optional<WavChunk> wsmp;
	std::optional<WavChunk> smpl;
};

LoopChunks find_loop_chunks(ByteSource &bytes)
{
	LoopChunks found;
	WavChunkReader reader(bytes);

	for (size_t chunks = 0; chunks < max_wav_chunks; chunks++) {
		const std::optional<WavChunk> chunk = reader.Next();

		if (!chunk)
			break;

		if (chunk->id == fourcc('w', 's', 'm', 'p') && !found.wsmp)
			found.wsmp = chunk;

		if (chunk->id == fourcc('s', 'm', 'p', 'l') && !found.smpl)
			found.smpl = chunk;
	}

	return found;
}

// False if the chunk is shorter than the header, or runs past the end of the file.
bool read_loop_header(ByteSource &bytes, const WavChunk &chunk, uint8_t *header, const size_t header_size)
{
	if (chunk.bytes < header_size || chunk.bytes < chunk.claimed_bytes)
		return false;

	return bytes.ReadAt(chunk.offset, header, header_size) == header_size;
}

// Empty if the chunk is too small for the loops it claims.
std::vector<WavLoop> read_loops(ByteSource &bytes, const WavChunk &chunk, const LoopTable &table)
{
	if (chunk.bytes < table.begin + uint64_t{table.loops} * table.loop_size)
		return {};

	std::vector<WavLoop> loops(std::min(table.loops, max_wav_loops));
	uint64_t offset = chunk.offset + table.begin;

	for (WavLoop &loop : loops) {
		uint8_t fields[loop_fields_size];
		bytes.ReadAt(offset, fields, sizeof(fields));

		loop = {.type = read32(fields + 4), .begin = read32(fields + 8), .length_or_last = read32(fields + 12)};
		offset += table.loop_size;
	}

	return loops;
}

LoopRegion wsmp_loop_region(ByteSource &bytes, const WavChunk &chunk)
{
	uint8_t header[wsmp_header_size];

	if (!read_loop_header(bytes, chunk, header, sizeof(header)))
		return {};

	const LoopTable table = {.begin = read32(header), .loops = read32(header + wsmp_loop_count_offset), .loop_size = wsmp_loop_size};

	for (const WavLoop &loop : read_loops(bytes, chunk, table)) {
		if (loop.type == loop_type_forward || loop.type == loop_type_release)
			return {.begin = loop.begin, .length = loop.length_or_last};
	}

	return {};
}

LoopRegion smpl_loop_region(ByteSource &bytes, const WavChunk &chunk)
{
	uint8_t header[smpl_header_size];

	if (!read_loop_header(bytes, chunk, header, sizeof(header)))
		return {};

	const LoopTable table = {.begin = smpl_header_size, .loops = read32(header + smpl_loop_count_offset), .loop_size = smpl_loop_size};

	for (const WavLoop &loop : read_loops(bytes, chunk, table)) {
		if (loop.type == loop_type_forward)
			return {.begin = loop.begin, .length = loop.length_or_last - loop.begin + 1};
	}

	return {};
}

}

LoopRegion FindWavLoopRegion(ByteSource &bytes)
{
	const auto [wsmp, smpl] = find_loop_chunks(bytes);

	if (wsmp) {
		const LoopRegion region = wsmp_loop_region(bytes, *wsmp);

		if (region.length)
			return region;
	}

	return smpl ? smpl_loop_region(bytes, *smpl) : LoopRegion{};
}

}
