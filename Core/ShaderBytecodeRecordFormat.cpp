#include "ShaderBytecodeRecordFormat.h"

#include <algorithm>
#include <cstring>

namespace xxmi::core {

bool shader_bytecode_record_less(const ShaderBytecodeRecordEntry &a, const ShaderBytecodeRecordEntry &b)
{
	if (a.stage != b.stage)
		return a.stage < b.stage;
	return a.hash < b.hash;
}

// Overflow safe: the offsets come from a file that may have been tampered with.
static bool entry_valid(const ShaderBytecodeRecordEntry &r, const ShaderBytecodeRecordFileHeader &header)
{
	if (r.stage >= ShaderStage::COUNT)
		return false;
	if (r.blob_size && (r.blob_offset > header.blob_size || r.blob_size > header.blob_size - r.blob_offset))
		return false;
	return true;
}

void ShaderBytecodeRecordIndex::reset()
{
	clear();
	header.magic = SHADER_BYTECODE_RECORD_CACHE_MAGIC;
	header.version = SHADER_BYTECODE_RECORD_CACHE_VERSION;
	header.next_epoch = 1;
}

void ShaderBytecodeRecordIndex::clear()
{
	std::memset(&header, 0, sizeof(header));
	records.clear();
}

std::vector<ShaderBytecodeRecordEntry>::iterator ShaderBytecodeRecordIndex::lower_bound(ShaderStage stage, uint64_t hash)
{
	ShaderBytecodeRecordEntry key;
	std::memset(&key, 0, sizeof(key));
	key.stage = stage;
	key.hash = hash;

	return std::lower_bound(records.begin(), records.end(), key, shader_bytecode_record_less);
}

ShaderBytecodeRecordEntry *ShaderBytecodeRecordIndex::find(ShaderStage stage, uint64_t hash)
{
	auto i = lower_bound(stage, hash);

	if (i == records.end() || i->stage != stage || i->hash != hash)
		return nullptr;
	return &*i;
}

ShaderBytecodeRecordEntry *ShaderBytecodeRecordIndex::find_or_insert(ShaderStage stage, uint64_t hash)
{
	auto i = lower_bound(stage, hash);

	if (i != records.end() && i->stage == stage && i->hash == hash)
		return &*i;

	ShaderBytecodeRecordEntry record;
	std::memset(&record, 0, sizeof(record));
	record.hash = hash;
	record.stage = stage;

	return &*records.insert(i, record);
}

bool ShaderBytecodeRecordIndex::prune_oldest(size_t max_records)
{
	if (records.size() <= max_records)
		return false;

	std::sort(records.begin(), records.end(),
			[](const ShaderBytecodeRecordEntry &a, const ShaderBytecodeRecordEntry &b) {
				return a.last_seen > b.last_seen;
			});

	records.resize(max_records);

	// Records must be back in (stage, hash) order for lower_bound() to work:
	std::sort(records.begin(), records.end(), shader_bytecode_record_less);
	return true;
}

std::vector<uint8_t> ShaderBytecodeRecordIndex::serialize()
{
	header.record_count = (uint32_t)records.size();

	size_t records_bytes = records.size() * sizeof(ShaderBytecodeRecordEntry);
	std::vector<uint8_t> out(sizeof(header) + records_bytes);

	std::memcpy(out.data(), &header, sizeof(header));
	if (records_bytes)
		std::memcpy(out.data() + sizeof(header), records.data(), records_bytes);

	return out;
}

bool ShaderBytecodeRecordIndex::parse(const uint8_t *data, size_t size)
{
	ShaderBytecodeRecordFileHeader h;

	if (size < sizeof(h))
		return false;
	std::memcpy(&h, data, sizeof(h));

	if (h.magic != SHADER_BYTECODE_RECORD_CACHE_MAGIC || h.version != SHADER_BYTECODE_RECORD_CACHE_VERSION)
		return false;

	size_t records_bytes = (size_t)h.record_count * sizeof(ShaderBytecodeRecordEntry);
	if (size != sizeof(h) + records_bytes)
		return false;

	std::vector<ShaderBytecodeRecordEntry> new_records(h.record_count);
	if (records_bytes)
		std::memcpy(new_records.data(), data + sizeof(h), records_bytes);

	// Validate every record: the (stage,
	// hash) sort invariant the binary search relies on, plus the blob ranges:
	for (size_t i = 0; i < new_records.size(); i++) {
		if (i && !shader_bytecode_record_less(new_records[i - 1], new_records[i]))
			return false;
		if (!entry_valid(new_records[i], h))
			return false;
	}

	header = h;
	records = std::move(new_records);
	return true;
}

} // namespace xxmi::core
