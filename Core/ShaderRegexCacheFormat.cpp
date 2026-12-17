#include "ShaderRegexCacheFormat.h"

#include <algorithm>
#include <cstring>

#include "BlobStoreFormat.h"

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
	ShaderRegexCacheRecord key;
	std::memset(&key, 0, sizeof(key));
	key.shader_type = stage;
	key.hash = hash;

	return std::lower_bound(records.begin(), records.end(), key, shader_regex_cache_record_less);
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

	ShaderRegexCacheRecord record;
	std::memset(&record, 0, sizeof(record));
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
	ShaderRegexCacheHeader h;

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
