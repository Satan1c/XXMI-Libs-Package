#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>
#include "Core/ShaderText.h"

// Constants and range checks shared by the packed shader cache formats and by the file layer that stores their blobs.
// Portable on purpose: the metadata parsers validate against them without any file IO.


namespace xxmi::core {

// append() pads every block up to this, so changing it silently invalidates existing blobs:
inline constexpr uint64_t BLOB_STORE_BLOCK_ALIGNMENT = 4096;

// Bound metadata allocation before trusting counts read from disk.
// This is not a bytecode limit; individual shaders use the blob's uint32_t size field:
inline constexpr size_t BLOB_STORE_METADATA_MAX = 64 * 1024 * 1024;

// Overflow safe: the offsets come from a file that may have been tampered with.
inline bool blob_store_range_valid(const uint64_t offset, const uint64_t size, const uint64_t end)
{
	return offset <= end && size <= end - offset;
}

// A record that claims a blob block must have it aligned and inside the blob.
// A size of 0 is tolerated: an old session that failed mid-append can leave such a record,
// and the next save repairs it with a fresh append:
inline bool blob_store_block_valid(const uint64_t offset, const uint64_t size, const uint64_t blob_size)
{
	if (!size)
		return true;
	return offset % BLOB_STORE_BLOCK_ALIGNMENT == 0 && blob_store_range_valid(offset, size, blob_size);
}

} // namespace xxmi::core

// On-disk format of the packed ShaderRegex cache metadata file ("ShaderRegexCache.dat"):
// a fixed size header, a flat array of fixed size records kept sorted by (stage,
// hash) for binary search, and a flat pool of match ids.
// The patched bytecode lives in a separate grow-only blob that the records point into;
// this header only describes and validates the metadata,
// so it can be tested without any file IO.



namespace xxmi::core {

// Bump on every change of the assembler or the patching logic that alters the output for the same input,
// not only on format changes: the ini hash cannot see those, so older entries would stay valid.
inline constexpr uint32_t SHADER_REGEX_CACHE_VERSION = 4;
inline constexpr uint32_t SHADER_REGEX_CACHE_MAGIC =
		'S' | ('R' << 8) | ('C' << 16) | ('X' << 24);

struct ShaderRegexCacheHeader {
	uint32_t magic;
	uint32_t version;
	uint32_t shader_regex_hash;
	uint32_t record_count;
	uint64_t blob_size;
	uint32_t match_pool_count;
	uint32_t flags;
};

struct ShaderRegexCacheRecord {
	uint64_t hash;
	uint32_t match_pool_index;
	uint32_t match_count;
	uint64_t blob_offset;
	uint32_t blob_size;
	ShaderStage shader_type; // single byte, on-disk layout unchanged
	uint8_t patched;
	uint16_t _pad;
};

static_assert(sizeof(ShaderRegexCacheHeader) == 32, "on-disk header layout");
static_assert(sizeof(ShaderRegexCacheRecord) == 32, "on-disk record layout");
static_assert(std::is_trivially_copyable_v<ShaderRegexCacheHeader>);
static_assert(std::is_trivially_copyable_v<ShaderRegexCacheRecord>);

bool shader_regex_cache_record_less(const ShaderRegexCacheRecord &a, const ShaderRegexCacheRecord &b);

// A cache is tied to the ShaderRegex generation hash it was built for;
// any other generation means every record in it is stale:
inline bool shader_regex_cache_generation_matches(const ShaderRegexCacheHeader &header, const uint32_t shader_regex_hash)
{
	return header.shader_regex_hash == shader_regex_hash;
}

// The in-memory form of the metadata file. The records stay sorted by
// (stage, hash) at all times, which parse() verifies for data from disk.
struct ShaderRegexCacheIndex {
	ShaderRegexCacheHeader header{};
	std::vector<ShaderRegexCacheRecord> records;
	std::vector<uint32_t> match_pool;

	void reset(uint32_t shader_regex_hash);
	void clear();

	ShaderRegexCacheRecord *find(ShaderStage stage, uint64_t hash);
	ShaderRegexCacheRecord *find_or_insert(ShaderStage stage, uint64_t hash);

	// Fills the record and pool counts of the header from the current contents,
	// then writes the header, records and match pool back to back:
	std::vector<uint8_t> serialize();

	// Replaces the contents only if the buffer is exactly the size its header announces and every record passes validation (sort order,
	// stage and pool/blob ranges). Leaves *this untouched otherwise:
	bool parse(const uint8_t *data, size_t size);

private:
	std::vector<ShaderRegexCacheRecord>::iterator lower_bound(ShaderStage stage, uint64_t hash);
};

} // namespace xxmi::core

namespace xxmi::core {

// Structural DXBC validation before passing cached bytes to a disassembler or driver.
// Returns the code chunk's version token; does not validate instructions.
bool shader_bytecode_dxbc_version(const void *data, size_t size, uint32_t *version);

// True if the bytes are structurally valid DXBC for the given stage:
bool shader_bytecode_matches_stage(const void *data, size_t size, ShaderStage stage);

} // namespace xxmi::core
