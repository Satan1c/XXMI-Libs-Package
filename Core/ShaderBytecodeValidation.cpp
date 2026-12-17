#include "ShaderBytecodeValidation.h"

#include <cstring>

#include "BlobStoreFormat.h"

namespace xxmi::core {

static constexpr size_t DXBC_HEADER_SIZE = 32;
static constexpr size_t DXBC_TOTAL_SIZE_OFFSET = 24;
static constexpr size_t DXBC_CHUNK_COUNT_OFFSET = 28;
static constexpr uint32_t DXBC_MAX_PROGRAM_TYPE = 5;

static uint32_t read_u32(const uint8_t *bytes, const size_t offset)
{
	uint32_t value;
	std::memcpy(&value, bytes + offset, sizeof(value));
	return value;
}

// Checks the chunk header and, for the code chunk, returns its version token through *version:
static bool chunk_valid(const uint8_t *bytes, const size_t size, const uint32_t offset, const uint32_t count, uint32_t *version, bool *is_code)
{
	*is_code = false;

	if (offset < DXBC_HEADER_SIZE + static_cast<uint64_t>(count) * 4 || !blob_store_range_valid(offset, 8, size))
		return false;

	const uint32_t length = read_u32(bytes, offset + 4);
	if (!blob_store_range_valid(static_cast<uint64_t>(offset) + 8, length, size))
		return false;

	if (std::memcmp(bytes + offset, "SHEX", 4) != 0 && std::memcmp(bytes + offset, "SHDR", 4) != 0)
		return true;

	if (length < 8 || length % 4)
		return false;

	*version = read_u32(bytes, offset + 8);
	if (read_u32(bytes, offset + 12) != length / 4 || *version >> 16 > DXBC_MAX_PROGRAM_TYPE)
		return false;

	*is_code = true;
	return true;
}

bool shader_bytecode_dxbc_version(const void *data, const size_t size, uint32_t *version)
{
	if (!data || size < DXBC_HEADER_SIZE || size > UINT32_MAX || std::memcmp(data, "DXBC", 4) != 0)
		return false;

	const auto *bytes = reinterpret_cast<const uint8_t *>(data);
	const uint32_t total = read_u32(bytes, DXBC_TOTAL_SIZE_OFFSET);
	const uint32_t count = read_u32(bytes, DXBC_CHUNK_COUNT_OFFSET);
	if (total != size || !count || count > (size - DXBC_HEADER_SIZE) / 4)
		return false;

	bool found = false;
	for (uint32_t i = 0; i < count; ++i) {
		bool is_code;
		if (!chunk_valid(bytes, size, read_u32(bytes, DXBC_HEADER_SIZE + i * 4), count, version, &is_code))
			return false;
		found |= is_code;
	}
	return found;
}

bool shader_bytecode_matches_stage(const void *data, const size_t size, const ShaderStage stage)
{
	uint32_t version;
	return shader_bytecode_dxbc_version(data, size, &version)
			&& shader_stage_from_dxbc_type(version >> 16) == stage;
}

} // namespace xxmi::core
