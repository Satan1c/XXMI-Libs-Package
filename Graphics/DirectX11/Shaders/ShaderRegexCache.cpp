#include "ShaderRegex.h"
#include "BlobStore.h"
#include "Core/ShaderCacheConfig.h"
#include "../globals.h"
#include "Core/Logging/log.h"
#include "../../../Core/BlobStoreFormat.h"
#include "../../../Core/ShaderBytecodeValidation.h"
#include "../../../Core/ShaderRegexCacheFormat.h"
#include "../../../Core/ShaderStage.h"

#include <atomic>
#include <mutex>

using xxmi::core::BLOB_STORE_METADATA_MAX;
using xxmi::core::ShaderRegexCacheIndex;
using xxmi::core::ShaderRegexCacheRecord;
using xxmi::core::ShaderStage;
using xxmi::core::shader_bytecode_matches_stage;
using xxmi::core::shader_regex_cache_generation_matches;
using xxmi::core::shader_stage_from_label;

// The packed ShaderRegex cache (version 2).
// Replaces the old per-shader "<hash>-<type>_regex.dat/.bin" files,
// which are no longer read or written.
// The format of the metadata file lives in Core/ShaderRegexCacheFormat.h;
// the patched bytecode lives in a single grow-only "ShaderRegexCache.blob" made up of 4KiB aligned blocks that are streamed through a small sliding window on demand (see BlobStore.h),
// so the whole blob is never loaded into memory and repeated accesses to the same block (e.g.
// after a config reload re-links the command lists) are served straight from the window.
// Dead blocks (a re-saved record or an unpatched record) are simply skipped over by the record offsets,
// and the whole pair is compacted by wiping whenever the ShaderRegex generation changes.

static void shader_regex_cache_get_paths(const wchar_t *cache_path, wchar_t *dat_path, wchar_t *blob_path)
{
	// Zero first so a failed swprintf_s can't leave a garbage path behind:
	dat_path[0] = 0;
	if (blob_path)
		blob_path[0] = 0;

	swprintf_s(dat_path, MAX_PATH, L"%ls\\ShaderRegexCache.dat", cache_path);
	if (blob_path)
		swprintf_s(blob_path, MAX_PATH, L"%ls\\ShaderRegexCache.blob", cache_path);
}

// Copies the settings under mCriticalSection, so read() can run without it:
ShaderCacheConfig shader_cache_config_snapshot()
{
	ShaderCacheConfig cfg = {};

	wcscpy_s(cfg.cache_path, G->shaders.SHADER_CACHE_PATH);
	cfg.read_ahead = G->shaders.SHADER_CACHE_READ_AHEAD;
	cfg.cache_shaders = G->shaders.CACHE_SHADERS;
	cfg.disable_regex_cache = G->shaders.DISABLE_REGEX_CACHE;
	cfg.regex_hash = shader_regex_hash;
	cfg.regex_group_count = shader_regex_group_index.size();

	return cfg;
}

static ShaderRegexCacheHit read_failed(ShaderRegexCacheFailureReason reason)
{
	ShaderRegexCacheHit hit;

	hit.reason = reason;
	return hit;
}

// Holds the packed ShaderRegex cache:
// the in-memory record index and the grow-only bytecode blob.
// All state here is guarded by shader_regex_cache_mutex;
// the public read/save_meta/save_bin/flush methods assume the lock is already held by their free-function wrappers.
class ShaderRegexCacheStore {
public:
	ShaderRegexCacheHit read(const ShaderCacheConfig &cfg, UINT64 hash, const wchar_t *shader_type);
	void save_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
			bool patched, std::string *asm_text, std::wstring *tagline);
	void save_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode);

	// Writes the metadata out if new records were queued since the last flush.
	// Called from the per-frame seam so the on-disk index stays at most one frame behind the in-memory state (the blob itself is always appended to immediately):
	bool flush();

	// Safe to call without the mutex.
	// The per-frame flush uses this to skip the lock entirely when there is nothing to write,
	// so the render thread is not blocked behind an in-progress ensure_valid() file I/O:
	bool is_dirty() const { return metadata_dirty.load(std::memory_order_relaxed); }

private:
	bool loaded = false;
	std::wstring metadata_path;

	// The settings of the call in progress, so file IO never reads G:
	ShaderCacheConfig config;

	// Atomic so is_dirty() can be read without the mutex; every mutation still happens under shader_regex_cache_mutex:
	std::atomic<bool> metadata_dirty{ false };
	ShaderRegexCacheIndex index;

	// Grow-only bytecode blob, streamed through a small sliding window.
	// Shared machinery with the ShaderBytecodeRecord ledger:
	BlobStore blob;

	bool persist_metadata();
	bool metadata_load(const wchar_t *dat_path);
	void reset_state();
	void wipe_files();
	bool create_metadata();
	bool ensure_valid(const ShaderCacheConfig &cfg, bool create_if_missing, ShaderRegexCacheFailureReason *reason = nullptr);
};

// Protects the store from the per-frame flush, which runs outside the global critical section.
// Linking command lists separately requires mCriticalSection.
// Lock order: mCriticalSection -> shader_regex_cache_mutex, never the reverse:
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
	const wchar_t *dat_path = metadata_path.c_str();

	// The metadata is persisted by blob_store_metadata_write() to a temp file that is atomically renamed over the real file so a crash at any point can never leave a half-written cache behind.
	// The blob is always appended to *before* this runs,
	// so the persisted metadata never references bytecode that isn't on disk yet:
	std::vector<uint8_t> out = index.serialize();

	if (!blob_store_metadata_write(dat_path, out.data(), out.size())) {
		LogWarning("ShaderRegexCache: persist_metadata write to %S FAILED (records=%u match_pool=%u size=%Iu)\n",
				dat_path, index.header.record_count, index.header.match_pool_count, out.size());
		return false;
	}

	// Cleared only after a successful write so a failed flush is retried:
	metadata_dirty = false;
	return true;
}

// Trust boundary for a file that may be truncated, corrupt or tampered with.
// index.parse() validates everything before adopting it,
// so a false return leaves the index exactly as it was.
bool ShaderRegexCacheStore::metadata_load(const wchar_t *dat_path)
{
	std::vector<uint8_t> buf;

	if (!blob_store_metadata_read(dat_path, &buf))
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

	shader_regex_cache_get_paths(config.cache_path, dat_path, blob_path);

	reset_state();

	blob_store_delete(dat_path);
	blob_store_delete(blob_path);
}

bool ShaderRegexCacheStore::create_metadata()
{
	const wchar_t *dat_path = metadata_path.c_str();

	index.reset(config.regex_hash);
	loaded = true;
	metadata_dirty = true;

	if (!persist_metadata()) {
		LogWarning("ShaderRegexCache: create_metadata failed to persist %S (shader_regex_hash=%08x)\n",
				dat_path, config.regex_hash);
		reset_state();
		return false;
	}

	LogInfo("ShaderRegexCache: cache created at %S (generation %08x)\n", dat_path, config.regex_hash);
	return true;
}

// Loads the metadata into memory, or (re)creates it if create_if_missing.
// The cache is tied to the ShaderRegex generation hash:
// if it doesn't match the current shader_regex_hash the whole pair is discarded (and recreated from scratch on the next write) so no stale cache is ever used.
// On failure, reason (optional) distinguishes "what was on disk is not usable" from "it is usable but belongs to an older generation";
// the first can mean a truncated or damaged file:
bool ShaderRegexCacheStore::ensure_valid(const ShaderCacheConfig &cfg, bool create_if_missing, ShaderRegexCacheFailureReason *reason)
{
	wchar_t dat_path[MAX_PATH], blob_path[MAX_PATH];
	ShaderRegexCacheFailureReason local_reason = ShaderRegexCacheFailureReason::NONE;
	ShaderRegexCacheFailureReason *failure_reason = reason ? reason : &local_reason;

	config = cfg;
	shader_regex_cache_get_paths(config.cache_path, dat_path, blob_path);

	*failure_reason = ShaderRegexCacheFailureReason::NONE;
	if (blob.set_path(blob_path))
		reset_state();
	blob.set_read_ahead(config.read_ahead);
	metadata_path = dat_path;

	// A loaded store means the file was present until the wipe below:
	const bool was_loaded = loaded;

	// We may already have the cache loaded from a previous config reload.
	// If the ShaderRegex generation changed since then it's all stale:
	if (loaded) {
		if (shader_regex_cache_generation_matches(index.header, config.regex_hash)) {
			blob.set_logical_end(index.header.blob_size);
			return true;
		}

		if (!create_if_missing) {
			reset_state();
			*failure_reason = ShaderRegexCacheFailureReason::STALE_GENERATION;
			return false;
		}

		wipe_files();
	}

	// The blob is grow-only,
	// so it only ever needs to be at least as large as the metadata claims:
	if (!metadata_load(dat_path)) {
		reset_state();
		*failure_reason = ShaderRegexCacheFailureReason::CORRUPT_METADATA;
	} else if (!shader_regex_cache_generation_matches(index.header, config.regex_hash)) {
		reset_state();
		*failure_reason = ShaderRegexCacheFailureReason::STALE_GENERATION;
	} else if (!blob.validate(index.header.blob_size)) {
		reset_state();
		*failure_reason = ShaderRegexCacheFailureReason::CORRUPT_METADATA;
	} else {
		blob.set_logical_end(index.header.blob_size);
		loaded = true;
		LogInfo("ShaderRegexCache: loaded %u records from %S (blob %Iu, generation %08x)\n",
				(unsigned)index.records.size(), dat_path, (uint64_t)index.header.blob_size, index.header.shader_regex_hash);
		return true;
	}

	if (!create_if_missing)
		return false;

	// Probed here, not per call: the caller holds the global lock.
	const bool metadata_exists = was_loaded || GetFileAttributesW(dat_path) != INVALID_FILE_ATTRIBUTES;

	// A cold start or a generation change is expected and only worth an Info line;
	// a file that exists but cannot be used is worth a warning:
	if (metadata_exists && *failure_reason == ShaderRegexCacheFailureReason::CORRUPT_METADATA)
		LogWarning("ShaderRegexCache: invalid cache %S, recreating for generation %08x\n",
				dat_path, config.regex_hash);
	else
		LogInfo("ShaderRegexCache: cache not present or stale at %S; creating generation %08x\n",
				dat_path, config.regex_hash);
	wipe_files();

	return create_metadata();
}

static void link_group(uint32_t match_id, UINT64 hash, const wchar_t *shader_type, bool patched, std::wstring *tagline, bool link_now)
{
	// The ShaderRegex groups are sorted and since the cached hash already matched the map should be identical to when the cache was made,
	// so we can use that to find the matching groups without having to do an expensive lookup by name:
	ShaderRegexGroup *group = shader_regex_group_index[match_id];

	LogDebug("ShaderRegexCache: %S %016I64x matches [%S]\n",
			shader_type, hash, group->ini_section.c_str());

	if (patched && tagline)
		tagline->append(std::wstring(L"[") + group->ini_section + std::wstring(L"]"));

	if (link_now)
		group->link_command_lists_and_filter_index(hash);
}

// Looks up one shader and reads its patched bytecode, if any, without touching G or the ShaderRegex groups:
// cfg stands in for the settings, so the caller need not hold mCriticalSection.
// Linking the matched groups is left to link_shader_regex_cache_hit(), which does need it.
// hit.reason says why the verdict was NO_CACHE;
// the analysis path is identical either way, so it is a diagnostic only.
ShaderRegexCacheHit ShaderRegexCacheStore::read(const ShaderCacheConfig &cfg, UINT64 hash, const wchar_t *shader_type)
{
	ShaderRegexCacheHit hit;
	ShaderRegexCacheRecord *record;
	ShaderStage stage;
	uint32_t i;

	// Diagnostic option: never load from the packed cache,
	// forcing the full deferred analysis path (useful for testing without the cache):
	if (cfg.disable_regex_cache)
		return read_failed(ShaderRegexCacheFailureReason::DISABLED);

	if (!cfg.cache_path[0])
		return read_failed(ShaderRegexCacheFailureReason::NO_CACHE_PATH);

	stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return read_failed(ShaderRegexCacheFailureReason::INVALID_STAGE);

	// ensure_valid() reports the specific reason the cache was not usable:
	if (!ensure_valid(cfg, false, &hit.reason))
		return hit;

	record = index.find(stage, hash);
	if (!record)
		return read_failed(ShaderRegexCacheFailureReason::NO_RECORD);

	// num_matches may be 0, which means the ShaderRegex didn't match the shader,
	// but we cache it anyway to skip processing the shader again.
	// We don't really need any special handling for this case,
	// since returning MATCH will already skip that handling in the caller,
	// but we return a special value so the caller can log it appropriately.
	if (record->match_count == 0) {
		hit.verdict = ShaderRegexCache::NO_MATCH;
		return hit;
	}

	// Validate the entire hit before linking anything.
	// A late failure must not leave partial command-list links or a tagline for the fallback analysis:
	for (i = 0; i < record->match_count; i++) {
		if (index.match_pool[record->match_pool_index + i] >= cfg.regex_group_count)
			return read_failed(ShaderRegexCacheFailureReason::MATCH_POOL_OOB);
	}

	if (record->patched) {
		// A blob_size of 0 means the metadata was saved before the bytecode was assembled (e.g.
		// assembly failed last time around) - treat it as a cache miss and re-analyse the shader:
		if (!record->blob_size)
			return read_failed(ShaderRegexCacheFailureReason::RECORD_NO_BYTECODE);

		hit.bytecode.resize(record->blob_size);
		if (!blob.read(record->blob_offset, record->blob_size, hit.bytecode.data())
		 || !shader_bytecode_matches_stage(hit.bytecode.data(), hit.bytecode.size(), stage))
			return read_failed(ShaderRegexCacheFailureReason::BLOB_READ_FAILED);
	}

	hit.match_ids.assign(index.match_pool.begin() + record->match_pool_index,
			index.match_pool.begin() + record->match_pool_index + record->match_count);
	hit.patched = record->patched;
	hit.verdict = record->patched ? ShaderRegexCache::PATCH : ShaderRegexCache::MATCH;

	return hit;
}

// Not a pure query:
// it appends each matched group's ini section to tagline,
// and it re-links the matched groups' command lists into G->mShaderOverrideMap via link_command_lists_and_filter_index() so the shader draws as if its [ShaderOverride] had been parsed.
// The caller holds mCriticalSection for these global command-list edits.
// With link_now false only the tagline is built, and the caller links later.
void link_shader_regex_cache_hit(const ShaderRegexCacheHit &hit, UINT64 hash, const wchar_t *shader_type, std::wstring *tagline, bool link_now)
{
	for (uint32_t match_id : hit.match_ids)
		link_group(match_id, hash, shader_type, hit.patched, tagline, link_now);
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
			LogDebug("Removed stale ShaderRegex assembly file %S\n", path);
		return;
	}

	wfopen_ensuring_access(&f, path, L"wb");
	if (!f) {
		LogWarning("Error storing ShaderRegex assembly to %S\n", path);
		return;
	}

	fprintf_s(f, "%S\n", tagline->c_str());
	fwrite(asm_text->c_str(), 1, asm_text->size(), f);

	fclose(f);
	LogDebug("Storing ShaderRegex assembly to %S\n", path);
}

// Two independent concerns, in two phases.
// The cache bookkeeping commits the record in memory only:
// the disk write is deferred to flush() so a first analysis does not trigger a full metadata rewrite.
// The fixed-format export is a separate pre-existing concern, run first so no early return in the cache block can skip it.
void ShaderRegexCacheStore::save_meta(UINT64 hash, const wchar_t *shader_type, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline)
{
	if (!G->shaders.SHADER_CACHE_PATH[0] || (!G->shaders.CACHE_SHADERS && !G->shaders.EXPORT_FIXED))
		return;

	if (G->shaders.EXPORT_FIXED)
		export_fixed_assembly(hash, shader_type, patched, asm_text, tagline);

	if (G->shaders.CACHE_SHADERS && !G->shaders.DISABLE_REGEX_CACHE) {
		ShaderRegexCacheRecord *record;
		ShaderStage stage;

		stage = shader_stage_from_label(shader_type);
		if (stage == ShaderStage::INVALID)
			return;

		if (!ensure_valid(shader_cache_config_snapshot(), true)) {
			LogWarning("ShaderRegexCache: save_meta %S %016I64x aborted - cache not usable\n", shader_type, hash);
			return;
		}

		// Bound the serialised metadata before growing either vector.
		// The extra record is a conservative allowance when this is an update:
		uint64_t required = sizeof(index.header) + (uint64_t)(index.records.size() + 1) * sizeof(ShaderRegexCacheRecord)
				+ ((uint64_t)index.match_pool.size() + match_ids->size()) * sizeof(uint32_t);
		if (required > BLOB_STORE_METADATA_MAX)
			return;

		record = index.find_or_insert(stage, hash);

		// TODO: When we have a condition field in ShaderRegex:
		// The evaluations of *all* valid conditions (not just those matched) must qualify the cache,
		// either by encoding them in the filename or extending the metadata format.

		// The old code deleted the stale .bin file here since the bytecode and metadata were separate per-shader files.
		// In the packed format the record is the single source of truth:
		// clearing patched (and/or the blob_size of a PATCH record that never had its bytecode written) is enough to stop the stale blob block from ever being loaded.
		record->patched = patched;

		// Same-generation re-analysis normally produces the same count:
		// reuse that slice rather than accumulating copies on every retry.
		// New records and changed-count repairs append; old files may already contain holes:
		if (record->match_count == match_ids->size()) {
			if (!match_ids->empty())
				std::copy(match_ids->begin(), match_ids->end(),
						index.match_pool.begin() + record->match_pool_index);
		} else {
			record->match_pool_index = (uint32_t)index.match_pool.size();
			record->match_count = (uint32_t)match_ids->size();
			index.match_pool.insert(index.match_pool.end(), match_ids->begin(), match_ids->end());
		}

		LogDebug("ShaderRegexCache: save_meta %S %016I64x record updated (matches=%u pool_total=%u patched=%d)\n",
				shader_type, hash, (unsigned)record->match_count, (unsigned)index.match_pool.size(), (int)patched);

		// Defer the disk write until the per-frame flush so we don't block the render thread with a full metadata rewrite on every shader:
		metadata_dirty = true;
	}
}

void ShaderRegexCacheStore::save_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode)
{
	ShaderRegexCacheRecord *record;
	ShaderStage stage;

	if (!G->shaders.SHADER_CACHE_PATH[0] || !G->shaders.CACHE_SHADERS || G->shaders.DISABLE_REGEX_CACHE)
		return;
	if (!bytecode || bytecode->empty() || bytecode->size() > UINT32_MAX)
		return;

	stage = shader_stage_from_label(shader_type);
	if (stage == ShaderStage::INVALID)
		return;

	if (!ensure_valid(shader_cache_config_snapshot(), true)) {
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

	// Validate before appending: load() refuses anything this rejects,
	// so a bad assemble would strand a dead block and cost a re-analysis every session:
	if (!shader_bytecode_matches_stage(bytecode->data(), bytecode->size(), stage)) {
		LogOverlayW(LOG_WARNING,
				L"ShaderRegex output for %016I64x-%ls failed bytecode container or stage validation; cache entry skipped\n",
				hash, shader_type);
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

	LogDebug("ShaderRegexCache: save_bin %S %016I64x at blob offset %Iu (%u bytes, logical end %Iu)\n",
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

ShaderRegexCacheHit read_shader_regex_cache(const ShaderCacheConfig &cfg, UINT64 hash, const wchar_t *shader_type)
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	return shader_regex_cache_store.read(cfg, hash, shader_type);
}

void save_shader_regex_cache_bin(UINT64 hash, const wchar_t *shader_type, vector<byte_t> *bytecode)
{
	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	shader_regex_cache_store.save_bin(hash, shader_type, bytecode);
}

bool shader_regex_cache_flush()
{
	// Checked before taking the mutex, not after:
	// a flush with nothing queued is the overwhelmingly common case,
	// and taking the cache lock here would block the render thread behind whichever analysis is inside ensure_valid() doing file I/O.
	// The store's own flush() re-checks metadata_dirty under the lock, so this is only an early-out:
	if (!shader_regex_cache_store.is_dirty())
		return true;

	std::lock_guard<std::mutex> lock(shader_regex_cache_mutex);
	return shader_regex_cache_store.flush();
}
