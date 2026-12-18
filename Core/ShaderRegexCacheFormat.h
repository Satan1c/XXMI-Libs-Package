#pragma once

// On-disk format of the packed ShaderRegex cache metadata file ("ShaderRegexCache.dat"):
// a fixed size header, a flat array of fixed size records kept sorted by (stage,
// hash) for binary search, and a flat pool of match ids.
// The patched bytecode lives in a separate grow-only blob that the records point into;
// this header only describes and validates the metadata,
// so it can be tested without any file IO.

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "ShaderStage.h"

namespace xxmi::core {

// Bump on every change of the assembler or the patching logic that alters the output for the same input,
// not only on format changes: the ini hash cannot see those, so older entries would stay valid.
inline constexpr uint32_t SHADER_REGEX_CACHE_VERSION = 3;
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
