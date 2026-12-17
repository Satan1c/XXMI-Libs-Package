#pragma once

// On-disk format of the ShaderBytecodeRecord ledger metadata file ("ShaderBytecodeRecord.dat"):
// a fixed size header followed by fixed size records kept sorted by (stage,
// hash) for binary search.
// The original bytecode lives in a separate grow-only blob that the records point into;
// this header only describes and validates the metadata,
// so it can be tested without any file IO.

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "ShaderStage.h"

namespace xxmi::core {

inline constexpr uint32_t SHADER_BYTECODE_RECORD_CACHE_MAGIC =
		'S' | ('B' << 8) | ('R' << 16) | ('C' << 24);
inline constexpr uint32_t SHADER_BYTECODE_RECORD_CACHE_VERSION = 1;

// Cap on the number of records kept.
// The ledger is generation-independent so it grows across ShaderRegex reloads;
// when the cap is exceeded the oldest (by last_seen) records are pruned.
// Their blob blocks stay behind in the grow-only blob file (dead blocks are skipped over by record offsets):
inline constexpr size_t SHADER_BYTECODE_RECORD_MAX = 16384;

// Fixed-size on-disk record for original (unpatched) shader bytecode preserved in ShaderBytecodeRecord.blob:
struct ShaderBytecodeRecordEntry {
	uint64_t hash;
	uint64_t blob_offset;
	uint32_t blob_size;
	uint32_t last_seen;     // monotonic epoch counter; higher = more recent
	uint32_t access_count;
	uint16_t flags;         // future: DERIVED_DATA_PRESENT etc.
	ShaderStage stage;
	uint8_t _pad;
};

struct ShaderBytecodeRecordFileHeader {
	uint32_t magic;
	uint32_t version;
	uint32_t record_count;
	uint32_t flags;
	uint64_t blob_size;
	// Bumped on each save; entry::last_seen stores the epoch at write time.
	// rebase_epochs_before_wrap() renumbers the live epochs before this counter would wrap.
	uint32_t next_epoch;
	uint32_t reserved;      // formerly the high half of the original uint64 epoch
};

static_assert(sizeof(ShaderBytecodeRecordEntry) == 32, "on-disk record layout");
static_assert(sizeof(ShaderBytecodeRecordFileHeader) == 32, "on-disk header layout");
static_assert(std::is_trivially_copyable_v<ShaderBytecodeRecordEntry>);
static_assert(std::is_trivially_copyable_v<ShaderBytecodeRecordFileHeader>);

bool shader_bytecode_record_less(const ShaderBytecodeRecordEntry &a, const ShaderBytecodeRecordEntry &b);

// The in-memory form of the metadata file. The records stay sorted by
// (stage, hash) at all times, which parse() verifies for data from disk.
struct ShaderBytecodeRecordIndex {
	ShaderBytecodeRecordFileHeader header{};
	std::vector<ShaderBytecodeRecordEntry> records;

	void reset();
	void clear();

	ShaderBytecodeRecordEntry *find(ShaderStage stage, uint64_t hash);
	ShaderBytecodeRecordEntry *find_or_insert(ShaderStage stage, uint64_t hash);

	// Call before taking record pointers for a save.
	// Sorts the records twice at the wrap point, which invalidates any pointer into them:
	void rebase_epochs_before_wrap();

	// Trims to max_records, keeping the most recently seen.
	// Returns true if anything was removed:
	bool prune_oldest(size_t max_records);

	// Fills the record count of the header from the current contents,
	// then writes the header and records back to back:
	std::vector<uint8_t> serialize();

	// Replaces the contents only if the buffer is exactly the size its header announces and every record passes validation (sort order,
	// stage and blob range). Leaves *this untouched otherwise:
	bool parse(const uint8_t *data, size_t size);

private:
	std::vector<ShaderBytecodeRecordEntry>::iterator lower_bound(ShaderStage stage, uint64_t hash);
};

} // namespace xxmi::core
