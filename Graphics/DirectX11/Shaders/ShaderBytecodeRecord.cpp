#include "ShaderBytecodeRecord.h"
#include "ShaderStore.h"
#include "../globals.h"
#include "Core/Logging/log.h"
#include "../../../Core/ShaderBytecodeRecordFormat.h"

#include <mutex>

using xxmi::core::SHADER_BYTECODE_RECORD_MAX;
using xxmi::core::ShaderBytecodeRecordEntry;
using xxmi::core::ShaderBytecodeRecordIndex;
using xxmi::core::ShaderStage;
using xxmi::core::shader_stage_from_label;

// Similar in spirit to ShaderRegexCacheStore,
// but this ledger stores the *original* (unpatched) bytecode, keyed only by (stage, hash).
// It survives ShaderRegex generation wipes so the async pre-deferred analysis workers can always get the original bytecode for a shader even after the regex cache was regenerated,
// and it also feeds frame analysis.
class ShaderBytecodeRecordStore {
public:
	bool load(UINT64 hash, const wchar_t *shader_type, std::vector<uint8_t> *bytecode);
	void save(UINT64 hash, const wchar_t *shader_type, const std::vector<uint8_t> *bytecode);

	// Writes the metadata out if records were queued since the last flush.
	// Called from the per-frame seam, exactly like the ShaderRegex cache:
	bool flush();

private:
	bool loaded = false;
	bool metadata_dirty = false;
	ShaderBytecodeRecordIndex index;

	BlobStore blob;

	void get_paths(wchar_t *dat_path, wchar_t *blob_path);
	bool persist_metadata();
	bool metadata_load(const wchar_t *dat_path);
	void reset_state();
	void wipe_files();
	bool create_metadata();
	bool ensure_valid(bool create_if_missing);
};

static std::mutex shader_bytecode_record_mutex;
static ShaderBytecodeRecordStore shader_bytecode_record_store;

void ShaderBytecodeRecordStore::get_paths(wchar_t *dat_path, wchar_t *blob_path)
{
	// blob_path may be nullptr when only the metadata (.dat) path is needed:
	dat_path[0] = 0;
	if (blob_path)
		blob_path[0] = 0;

	swprintf_s(dat_path, MAX_PATH, L"%ls\\ShaderBytecodeRecord.dat", G->shaders.SHADER_CACHE_PATH);
	if (blob_path)
		swprintf_s(blob_path, MAX_PATH, L"%ls\\ShaderBytecodeRecord.blob", G->shaders.SHADER_CACHE_PATH);
}

bool ShaderBytecodeRecordStore::persist_metadata()
{
	wchar_t dat_path[MAX_PATH];

	metadata_dirty = false;

	get_paths(dat_path, nullptr);

	// The metadata is persisted atomically by shader_store_metadata_write().
	// The blob is always appended to *before* this runs,
	// so the persisted metadata never references bytecode that isn't on disk yet:
	std::vector<uint8_t> out = index.serialize();

	if (!shader_store_metadata_write(dat_path, out.data(), out.size())) {
		LogWarning("ShaderBytecodeRecord: persist_metadata write to %S FAILED (records=%u size=%Iu)\n",
				dat_path, index.header.record_count, out.size());
		return false;
	}
	return true;
}

bool ShaderBytecodeRecordStore::metadata_load(const wchar_t *dat_path)
{
	std::vector<uint8_t> buf;

	if (!shader_store_metadata_read(dat_path, &buf))
		return false;

	return index.parse(buf.data(), buf.size());
}

void ShaderBytecodeRecordStore::reset_state()
{
	blob.close();

	index.clear();
	loaded = false;
	metadata_dirty = false;
}

void ShaderBytecodeRecordStore::wipe_files()
{
	wchar_t dat_path[MAX_PATH], blob_path[MAX_PATH];

	get_paths(dat_path, blob_path);

	reset_state();

	DeleteFile(dat_path);
	DeleteFile(blob_path);
}

bool ShaderBytecodeRecordStore::create_metadata()
{
	wchar_t dat_path[MAX_PATH];

	get_paths(dat_path, nullptr);

	index.reset();
	loaded = true;
	metadata_dirty = true;

	if (!persist_metadata()) {
		LogWarning("ShaderBytecodeRecord: create_metadata failed to persist %S\n", dat_path);
		reset_state();
		return false;
	}

	LogWarning("ShaderBytecodeRecord: cache created at %S\n", dat_path);
	return true;
}

bool ShaderBytecodeRecordStore::ensure_valid(bool create_if_missing)
{
	wchar_t dat_path[MAX_PATH], blob_path[MAX_PATH];

	get_paths(dat_path, blob_path);
	blob.set_path(blob_path);

	if (loaded) {
		blob.set_logical_end(index.header.blob_size);
		return true;
	}

	// The blob must be at least as large as the metadata claims:
	if (metadata_load(dat_path) && blob.validate(index.header.blob_size)) {
		blob.set_logical_end(index.header.blob_size);
		loaded = true;

		// Don't let the ledger grow unbounded across generations.
		// Prune the oldest records (the blob stays grow-only;
		// dead blocks are skipped over by the remaining record offsets):
		if (index.prune_oldest(SHADER_BYTECODE_RECORD_MAX))
			metadata_dirty = true;

		LogWarning("ShaderBytecodeRecord: loaded %u records from %S (blob %Iu)\n",
				(unsigned)index.records.size(), dat_path, (uint64_t)index.header.blob_size);
		return true;
	}

	reset_state();

	if (!create_if_missing)
		return false;

	LogInfo("ShaderBytecodeRecord: %S not present or invalid, (re)creating\n", dat_path);
	wipe_files();

	return create_metadata();
}

// Reads G, so the caller must hold G->locks.mCriticalSection.
bool ShaderBytecodeRecordStore::load(UINT64 hash, const wchar_t *shader_type, std::vector<uint8_t> *bytecode)
{
	ShaderBytecodeRecordEntry *record;

	if (!G->shaders.SHADER_CACHE_PATH[0] || !G->shaders.CACHE_SHADERS)
		return false;

	ShaderStage stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return false;

	if (!ensure_valid(false))
		return false;

	record = index.find(stage, hash);
	if (!record || !record->blob_size)
		return false;

	bytecode->resize(record->blob_size);
	return blob.read(record->blob_offset, record->blob_size, bytecode->data());
}

void ShaderBytecodeRecordStore::save(UINT64 hash, const wchar_t *shader_type, const std::vector<uint8_t> *bytecode)
{
	ShaderBytecodeRecordEntry *record;

	if (!G->shaders.SHADER_CACHE_PATH[0] || !G->shaders.CACHE_SHADERS)
		return;
	if (!bytecode || bytecode->empty())
		return;

	ShaderStage stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return;

	if (!ensure_valid(true)) {
		LogWarning("ShaderBytecodeRecord: save %S %016I64x aborted - cache not usable\n", shader_type, hash);
		return;
	}

	record = index.find(stage, hash);
	if (record) {
		// Already in the ledger - just refresh its recency and access count
		// (the bytecode is identical so no new blob block is needed):
		record->last_seen = (uint32_t)++index.header.next_epoch;
		record->access_count++;
		metadata_dirty = true;
		return;
	}

	uint64_t blob_offset;
	if (!blob.append(bytecode->data(), bytecode->size(), &blob_offset)) {
		LogWarning("ShaderBytecodeRecord: save %S %016I64x blob append failed (%Iu bytes)\n",
				shader_type, hash, bytecode->size());
		return;
	}

	// Insert only once the bytecode is on disk,
	// so a failed append can't leave a record pointing at nothing:
	record = index.find_or_insert(stage, hash);
	record->blob_offset = blob_offset;
	record->blob_size = (uint32_t)bytecode->size();
	record->last_seen = (uint32_t)++index.header.next_epoch;
	record->access_count = 1;
	record->flags = 0;
	index.header.blob_size = blob.logical_end();

	LogWarning("ShaderBytecodeRecord: saved %S %016I64x at blob offset %Iu (%u bytes)\n",
			shader_type, hash, (uint64_t)blob_offset, (unsigned)bytecode->size());

	// Defer the disk write until the per-frame flush, like the regex cache:
	metadata_dirty = true;
}

bool ShaderBytecodeRecordStore::flush()
{
	if (!metadata_dirty)
		return true;
	return persist_metadata();
}

void shader_bytecode_record_save(UINT64 hash, const wchar_t *shader_type, const std::vector<uint8_t> *bytecode)
{
	std::lock_guard<std::mutex> lock(shader_bytecode_record_mutex);
	shader_bytecode_record_store.save(hash, shader_type, bytecode);
}

bool shader_bytecode_record_load(UINT64 hash, const wchar_t *shader_type, std::vector<uint8_t> *bytecode)
{
	std::lock_guard<std::mutex> lock(shader_bytecode_record_mutex);
	return shader_bytecode_record_store.load(hash, shader_type, bytecode);
}

bool shader_bytecode_record_flush()
{
	std::lock_guard<std::mutex> lock(shader_bytecode_record_mutex);
	return shader_bytecode_record_store.flush();
}
