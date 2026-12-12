#include "ShaderRegex.h"
#include "ShaderStore.h"
#include "../globals.h"
#include "../../Common/log.h"
#include "../../../Core/ShaderRegexCacheFormat.h"
#include "../../../Core/ShaderStage.h"

#include <mutex>

using xxmi::core::ShaderRegexCacheIndex;
using xxmi::core::ShaderRegexCacheRecord;
using xxmi::core::ShaderStage;
using xxmi::core::shader_regex_cache_generation_matches;
using xxmi::core::shader_stage_from_label;

// The packed ShaderRegex cache (version 2).
// Replaces the old per-shader "<hash>-<type>_regex.dat/.bin" files,
// which are no longer read or written.
// The format of the metadata file lives in Core/ShaderRegexCacheFormat.h;
// the patched bytecode lives in a single grow-only "ShaderRegexCache.blob" made up of 4KiB aligned blocks that are streamed through a small sliding window on demand (see ShaderStore.h),
// so the whole blob is never loaded into memory and repeated accesses to the same block (e.g.
// after a config reload re-links the command lists) are served straight from the window.
// Dead blocks (a re-saved record or an unpatched record) are simply skipped over by the record offsets,
// and the whole pair is compacted by wiping whenever the ShaderRegex generation changes.

static void shader_regex_cache_get_paths(wchar_t *dat_path, wchar_t *blob_path)
{
	// Zero first so a failed swprintf_s can't leave a garbage path behind:
	dat_path[0] = 0;
	if (blob_path)
		blob_path[0] = 0;

	swprintf_s(dat_path, MAX_PATH, L"%ls\\ShaderRegexCache.dat", G->shaders.SHADER_CACHE_PATH);
	if (blob_path)
		swprintf_s(blob_path, MAX_PATH, L"%ls\\ShaderRegexCache.blob", G->shaders.SHADER_CACHE_PATH);
}

static ShaderRegexCache load_failed(ShaderRegexCacheFailureReason *out, ShaderRegexCacheFailureReason reason)
{
	if (out)
		*out = reason;
	return ShaderRegexCache::NO_CACHE;
}

// Holds the packed ShaderRegex cache:
// the in-memory record index and the grow-only bytecode blob.
// All state here is guarded by shader_regex_cache_mutex;
// the public load/save_meta/save_bin/flush methods assume the lock is already held by their free-function wrappers.
class ShaderRegexCacheStore {
public:
	ShaderRegexCache load(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode,
			std::wstring *tagline, ShaderRegexCacheFailureReason *reason);
	void save_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
			bool patched, std::string *asm_text, std::wstring *tagline);
	void save_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode);

	// Writes the metadata out if new records were queued since the last flush.
	// Called from the per-frame seam so the on-disk index stays at most one frame behind the in-memory state (the blob itself is always appended to immediately):
	bool flush();

private:
	bool loaded = false;
	bool metadata_dirty = false;
	ShaderRegexCacheIndex index;

	// Grow-only bytecode blob, streamed through a small sliding window.
	// Shared machinery with the ShaderBytecodeRecord ledger:
	BlobStore blob;

	bool persist_metadata();
	bool metadata_load(const wchar_t *dat_path);
	void reset_state();
	void wipe_files();
	bool create_metadata();
	bool ensure_valid(bool create_if_missing);
	void link_group(uint32_t match_id, UINT64 hash, const wchar_t *shader_type, bool patched, std::wstring *tagline);
};

// Serializes access to the cache state.
// This is required because apply_shader_regex_groups() is also called from CopyToFixes() (when a user marks a shader) which does not hold the global mCriticalSection,
// while DeferredShaderReplacement() (which does hold it) can be analysing a shader on another thread at the same time.
// Lock order must remain mCriticalSection -> shader_regex_cache_mutex;
// never acquire it in the other direction:
static std::mutex shader_regex_cache_mutex;
static ShaderRegexCacheStore shader_regex_cache_store;

bool ShaderRegexCacheStore::flush()
{
	if (!metadata_dirty)
		return true;
	return persist_metadata();
}

bool ShaderRegexCacheStore::persist_metadata()
{
	wchar_t dat_path[MAX_PATH];

	metadata_dirty = false;

	shader_regex_cache_get_paths(dat_path, nullptr);

	// The metadata is persisted by shader_store_metadata_write() to a temp file that is atomically renamed over the real file so a crash at any point can never leave a half-written cache behind.
	// The blob is always appended to *before* this runs,
	// so the persisted metadata never references bytecode that isn't on disk yet:
	std::vector<uint8_t> out = index.serialize();

	if (!shader_store_metadata_write(dat_path, out.data(), out.size())) {
		LogWarning("ShaderRegexCache: persist_metadata write to %S FAILED (records=%u match_pool=%u size=%Iu)\n",
				dat_path, index.header.record_count, index.header.match_pool_count, out.size());
		return false;
	}
	return true;
}

bool ShaderRegexCacheStore::metadata_load(const wchar_t *dat_path)
{
	std::vector<uint8_t> buf;

	if (!shader_store_metadata_read(dat_path, &buf))
		return false;

	return index.parse(buf.data(), buf.size());
}

void ShaderRegexCacheStore::reset_state()
{
	blob.close();

	index.clear();
	loaded = false;
	metadata_dirty = false;
}

void ShaderRegexCacheStore::wipe_files()
{
	wchar_t dat_path[MAX_PATH], blob_path[MAX_PATH];

	shader_regex_cache_get_paths(dat_path, blob_path);

	reset_state();

	DeleteFile(dat_path);
	DeleteFile(blob_path);
}

bool ShaderRegexCacheStore::create_metadata()
{
	wchar_t dat_path[MAX_PATH];

	shader_regex_cache_get_paths(dat_path, nullptr);

	index.reset(shader_regex_hash);
	loaded = true;
	metadata_dirty = true;

	if (!persist_metadata()) {
		LogWarning("ShaderRegexCache: create_metadata failed to persist %S (shader_regex_hash=%08x)\n",
				dat_path, shader_regex_hash);
		reset_state();
		return false;
	}

	LogWarning("ShaderRegexCache: cache created at %S (generation %08x)\n", dat_path, shader_regex_hash);
	return true;
}

// Loads the metadata into memory, or (re)creates it if create_if_missing.
// The cache is tied to the ShaderRegex generation hash:
// if it doesn't match the current shader_regex_hash the whole pair is discarded (and recreated from scratch on the next write) so no stale cache is ever used:
bool ShaderRegexCacheStore::ensure_valid(bool create_if_missing)
{
	wchar_t dat_path[MAX_PATH], blob_path[MAX_PATH];

	shader_regex_cache_get_paths(dat_path, blob_path);
	blob.set_path(blob_path);

	// We may already have the cache loaded from a previous config reload.
	// If the ShaderRegex generation changed since then it's all stale:
	if (loaded) {
		if (shader_regex_cache_generation_matches(index.header, shader_regex_hash)) {
			blob.set_logical_end(index.header.blob_size);
			return true;
		}

		if (!create_if_missing) {
			reset_state();
			return false;
		}

		wipe_files();
	}

	// The blob is grow-only,
	// so it only ever needs to be at least as large as the metadata claims:
	if (metadata_load(dat_path)
	 && shader_regex_cache_generation_matches(index.header, shader_regex_hash)
	 && blob.validate(index.header.blob_size)) {
		blob.set_logical_end(index.header.blob_size);
		loaded = true;
		LogWarning("ShaderRegexCache: loaded %u records from %S (blob %Iu, generation %08x)\n",
				(unsigned)index.records.size(), dat_path, (uint64_t)index.header.blob_size, index.header.shader_regex_hash);
		return true;
	}

	reset_state();

	if (!create_if_missing)
		return false;

	LogWarning("ShaderRegexCache: %S not present or invalid for generation %08x, (re)creating\n",
			dat_path, shader_regex_hash);
	wipe_files();

	return create_metadata();
}

void ShaderRegexCacheStore::link_group(uint32_t match_id, UINT64 hash, const wchar_t *shader_type, bool patched, std::wstring *tagline)
{
	// The ShaderRegex groups are sorted and since the cached hash already matched the map should be identical to when the cache was made,
	// so we can use that to find the matching groups without having to do an expensive lookup by name:
	ShaderRegexGroup *group = shader_regex_group_index[match_id];

	LogWarning("ShaderRegexCache: %S %016I64x matches [%S]\n",
			shader_type, hash, group->ini_section.c_str());

	if (patched && tagline)
		tagline->append(std::wstring(L"[") + group->ini_section + std::wstring(L"]"));

	group->link_command_lists_and_filter_index(hash);
}

ShaderRegexCache ShaderRegexCacheStore::load(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode, std::wstring *tagline, ShaderRegexCacheFailureReason *reason)
{
	ShaderRegexCacheRecord *record;
	ShaderStage stage;
	uint32_t i;

	if (reason)
		*reason = ShaderRegexCacheFailureReason::NONE;

	// Diagnostic option: never load from the packed cache,
	// forcing the full deferred analysis path (useful for testing without the cache):
	if (G->shaders.DISABLE_REGEX_CACHE)
		return load_failed(reason, ShaderRegexCacheFailureReason::DISABLED);

	if (!G->shaders.SHADER_CACHE_PATH[0])
		return load_failed(reason, ShaderRegexCacheFailureReason::NO_CACHE_PATH);

	stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return load_failed(reason, ShaderRegexCacheFailureReason::INVALID_STAGE);

	if (!ensure_valid(false))
		return load_failed(reason, ShaderRegexCacheFailureReason::STALE_GENERATION);

	record = index.find(stage, hash);
	if (!record)
		return load_failed(reason, ShaderRegexCacheFailureReason::NO_RECORD);

	// num_matches may be 0, which means the ShaderRegex didn't match the shader,
	// but we cache it anyway to skip processing the shader again.
	// We don't really need any special handling for this case,
	// since returning MATCH will already skip that handling in the caller,
	// but we return a special value so the caller can log it appropriately.
	if (record->match_count == 0)
		return ShaderRegexCache::NO_MATCH;

	for (i = 0; i < record->match_count; i++) {
		uint32_t match_id = index.match_pool[record->match_pool_index + i];
		if (match_id >= shader_regex_group_index.size())
			return load_failed(reason, ShaderRegexCacheFailureReason::MATCH_POOL_OOB);

		link_group(match_id, hash, shader_type, record->patched, tagline);
	}

	if (!record->patched)
		return ShaderRegexCache::MATCH;

	// A blob_size of 0 means the metadata was saved before the bytecode was assembled (e.g.
	// assembly failed last time around) - treat it as a cache miss and re-analyse the shader:
	if (!record->blob_size)
		return load_failed(reason, ShaderRegexCacheFailureReason::RECORD_NO_BYTECODE);

	bytecode->resize(record->blob_size);
	if (!blob.read(record->blob_offset, record->blob_size, bytecode->data()))
		return load_failed(reason, ShaderRegexCacheFailureReason::BLOB_READ_FAILED);

	return ShaderRegexCache::PATCH;
}

static void export_fixed_assembly(UINT64 hash, const wchar_t *shader_type, bool patched, std::string *asm_text, std::wstring *tagline)
{
	wchar_t path[MAX_PATH];
	FILE *f = nullptr;
	size_t suffix;

	suffix = swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls_regex.", G->shaders.SHADER_CACHE_PATH, hash, shader_type);
	wcscpy_s(path+suffix, MAX_PATH-suffix, L"txt");

	if (!patched) {
		if (DeleteFile(path))
			LogInfo("  Removed stale ShaderRegex assembly file %S\n", path);
		return;
	}

	wfopen_ensuring_access(&f, path, L"wb");
	if (!f) {
		LogInfo("  Error storing ShaderRegex assembly to %S\n", path);
		return;
	}

	fprintf_s(f, "%S\n", tagline->c_str());
	fwrite(asm_text->c_str(), 1, asm_text->size(), f);

	fclose(f);
	LogInfo("  Storing ShaderRegex assembly to %S\n", path);
}

void ShaderRegexCacheStore::save_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline)
{
	if (!G->shaders.SHADER_CACHE_PATH[0] || (!G->shaders.CACHE_SHADERS && !G->shaders.EXPORT_FIXED))
		return;

	if (G->shaders.CACHE_SHADERS && !G->shaders.DISABLE_REGEX_CACHE) {
		ShaderRegexCacheRecord *record;
		ShaderStage stage;

		stage = shader_stage_from_label(shader_type);
		if (stage == ShaderStage::INVALID)
			return;

		if (!ensure_valid(true)) {
			LogWarning("ShaderRegexCache: save_meta %S %016I64x aborted - cache not usable\n", shader_type, hash);
			return;
		}

		record = index.find_or_insert(stage, hash);

		// TODO: When we have a condition field in ShaderRegex:
		// The evaluations of *all* valid conditions (not just those matched) must qualify the cache,
		// either by encoding them in the filename or extending the metadata format.

		// The old code deleted the stale .bin file here since the bytecode and metadata were separate per-shader files.
		// In the packed format the record is the single source of truth:
		// clearing patched (and/or the blob_size of a PATCH record that never had its bytecode written) is enough to stop the stale blob block from ever being loaded.
		record->patched = patched;
		record->match_pool_index = (uint32_t)index.match_pool.size();
		record->match_count = (uint32_t)match_ids->size();
		index.match_pool.insert(index.match_pool.end(),
				match_ids->begin(), match_ids->end());

		LogWarning("ShaderRegexCache: save_meta %S %016I64x record updated (matches=%u pool=%u patched=%d)\n",
				shader_type, hash, (unsigned)record->match_count, (unsigned)index.match_pool.size(), (int)patched);

		// Defer the disk write until the per-frame flush so we don't block the render thread with a full metadata rewrite on every shader:
		metadata_dirty = true;
	}

	if (G->shaders.EXPORT_FIXED)
		export_fixed_assembly(hash, shader_type, patched, asm_text, tagline);
}

void ShaderRegexCacheStore::save_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode)
{
	ShaderRegexCacheRecord *record;
	ShaderStage stage;

	if (!G->shaders.SHADER_CACHE_PATH[0] || !G->shaders.CACHE_SHADERS || G->shaders.DISABLE_REGEX_CACHE)
		return;
	if (!bytecode || bytecode->empty())
		return;

	stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return;

	if (!ensure_valid(true)) {
		LogWarning("ShaderRegexCache: save_bin %S %016I64x aborted - cache not usable\n", shader_type, hash);
		return;
	}

	record = index.find(stage, hash);
	if (!record) {
		// save_shader_regex_cache_meta() should have run before this
		LogWarning("ShaderRegexCache: save_bin %S %016I64x no record (save_meta should run first)\n", shader_type, hash);
		return;
	}

	// The assembly can be re-run (e.g.
	// after a config reload) and usually produces identical bytecode.
	// Skip the append in that common case so the blob does not keep growing on every reload:
	if (record->blob_size == bytecode->size() && record->blob_size) {
		std::vector<byte_t> existing(bytecode->size());
		if (blob.read(record->blob_offset, record->blob_size, existing.data())
		 && existing == *bytecode)
			return;
	}

	uint64_t blob_offset;
	if (!blob.append(bytecode->data(), bytecode->size(), &blob_offset)) {
		LogWarning("ShaderRegexCache: save_bin %S %016I64x blob append failed (%Iu bytes)\n",
				shader_type, hash, bytecode->size());
		return;
	}

	record->blob_offset = blob_offset;
	record->blob_size = (uint32_t)bytecode->size();
	record->patched = 1;
	index.header.blob_size = blob.logical_end();

	LogWarning("ShaderRegexCache: save_bin %S %016I64x at blob offset %Iu (%u bytes, logical end %Iu)\n",
			shader_type, hash, (uint64_t)blob_offset, (unsigned)bytecode->size(), (uint64_t)index.header.blob_size);

	// Defer the disk write until the per-frame flush:
	metadata_dirty = true;
}

void save_shader_regex_cache_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline)
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	shader_regex_cache_store.save_meta(hash, shader_type, match_ids, patched, asm_text, tagline);
}

ShaderRegexCache load_shader_regex_cache(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode, std::wstring *tagline, ShaderRegexCacheFailureReason *reason)
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	return shader_regex_cache_store.load(hash, shader_type, bytecode, tagline, reason);
}

void save_shader_regex_cache_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode)
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	shader_regex_cache_store.save_bin(hash, shader_type, bytecode);
}

bool shader_regex_cache_flush()
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	return shader_regex_cache_store.flush();
}
