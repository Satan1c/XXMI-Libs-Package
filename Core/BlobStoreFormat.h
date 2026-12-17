#pragma once

// Constants and range checks shared by the packed shader cache formats and by the file layer that stores their blobs.
// Portable on purpose: the metadata parsers validate against them without any file IO.

#include <cstddef>
#include <cstdint>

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
