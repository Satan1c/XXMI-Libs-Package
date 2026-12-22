#include "Core/ShaderCacheFormat.h"
#include <cstring>
#include <algorithm>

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

namespace xxmi::core {

bool shader_regex_cache_record_less(const ShaderRegexCacheRecord &a, const ShaderRegexCacheRecord &b)
{
	if (a.shader_type != b.shader_type)
		return a.shader_type < b.shader_type;
	return a.hash < b.hash;
}

static bool record_valid(const ShaderRegexCacheRecord &r, const ShaderRegexCacheHeader &header)
{
	if (r.shader_type >= ShaderStage::COUNT)
		return false;
	if (!blob_store_range_valid(r.match_pool_index, r.match_count, header.match_pool_count))
		return false;
	if (!blob_store_block_valid(r.blob_offset, r.blob_size, header.blob_size))
		return false;
	if (r.patched > 1 || (r.patched && !r.match_count))
		return false;
	return true;
}

void ShaderRegexCacheIndex::reset(const uint32_t shader_regex_hash)
{
	clear();
	header.magic = SHADER_REGEX_CACHE_MAGIC;
	header.version = SHADER_REGEX_CACHE_VERSION;
	header.shader_regex_hash = shader_regex_hash;
}

void ShaderRegexCacheIndex::clear()
{
	std::memset(&header, 0, sizeof(header));
	records.clear();
	match_pool.clear();
}

std::vector<ShaderRegexCacheRecord>::iterator ShaderRegexCacheIndex::lower_bound(const ShaderStage stage, const uint64_t hash)
{
	ShaderRegexCacheRecord key{};
	key.shader_type = stage;
	key.hash = hash;

	return std::ranges::lower_bound(records, key, shader_regex_cache_record_less);
}

ShaderRegexCacheRecord *ShaderRegexCacheIndex::find(const ShaderStage stage, const uint64_t hash)
{
	const auto i = lower_bound(stage, hash);

	if (i == records.end() || i->shader_type != stage || i->hash != hash)
		return nullptr;
	return &*i;
}

ShaderRegexCacheRecord *ShaderRegexCacheIndex::find_or_insert(const ShaderStage stage, const uint64_t hash)
{
	const auto i = lower_bound(stage, hash);

	if (i != records.end() && i->shader_type == stage && i->hash == hash)
		return &*i;

	ShaderRegexCacheRecord record{};
	record.hash = hash;
	record.shader_type = stage;

	return &*records.insert(i, record);
}

std::vector<uint8_t> ShaderRegexCacheIndex::serialize()
{
	header.record_count = static_cast<uint32_t>(records.size());
	header.match_pool_count = static_cast<uint32_t>(match_pool.size());

	const size_t records_bytes = records.size() * sizeof(ShaderRegexCacheRecord);
	const size_t pool_bytes = match_pool.size() * sizeof(uint32_t);
	std::vector<uint8_t> out(sizeof(header) + records_bytes + pool_bytes);

	std::memcpy(out.data(), &header, sizeof(header));
	if (records_bytes)
		std::memcpy(out.data() + sizeof(header), records.data(), records_bytes);
	if (pool_bytes)
		std::memcpy(out.data() + sizeof(header) + records_bytes, match_pool.data(), pool_bytes);

	return out;
}

bool ShaderRegexCacheIndex::parse(const uint8_t *data, const size_t size)
{
	ShaderRegexCacheHeader h{};

	if (size < sizeof(h))
		return false;
	std::memcpy(&h, data, sizeof(h));

	if (h.magic != SHADER_REGEX_CACHE_MAGIC || h.version != SHADER_REGEX_CACHE_VERSION)
		return false;

	// The file must be exactly its expected size (header + fixed size records + flat match id pool) or it's not our file:
	const size_t records_bytes = static_cast<size_t>(h.record_count) * sizeof(ShaderRegexCacheRecord);
	const size_t pool_bytes = static_cast<size_t>(h.match_pool_count) * sizeof(uint32_t);
	if (size != sizeof(h) + records_bytes + pool_bytes)
		return false;

	std::vector<ShaderRegexCacheRecord> new_records(h.record_count);
	std::vector<uint32_t> new_pool(h.match_pool_count);
	if (records_bytes)
		std::memcpy(new_records.data(), data + sizeof(h), records_bytes);
	if (pool_bytes)
		std::memcpy(new_pool.data(), data + sizeof(h) + records_bytes, pool_bytes);

	// Validate every record: the (stage, hash) sort invariant the binary search relies on,
	// plus all the pool and blob ranges.
	// Anything off means the file was tampered with or truncated:
	for (size_t i = 0; i < new_records.size(); i++) {
		if (i && !shader_regex_cache_record_less(new_records[i - 1], new_records[i]))
			return false;
		if (!record_valid(new_records[i], h))
			return false;
	}

	header = h;
	records = std::move(new_records);
	match_pool = std::move(new_pool);
	return true;
}

} // namespace xxmi::core
