#include <d3d11_3.h>
#include <wrl/client.h>

#include "../D3D11Device.h"
#include "Core/Logging/log.h"
#include "../globals.h"
#include "../D3D11ScriptBackend.h"
#include "../Diagnostics/profiling.h"
#include "ShaderRegex.h"
#include "ShaderBytecodeRecord.h"
#include "Core/ShaderCacheConfig.h"

#include <optional>

ID3D11VertexShader* xxmi::d3d11::D3D11Context::SwitchVSShader(ID3D11VertexShader *shader)
{

	ID3D11VertexShader *pVertexShader;
	ID3D11ClassInstance *pClassInstances;
	UINT NumClassInstances = 0, i;

	// We can possibly save the need to get the current shader by saving the ClassInstances
	_orig->VSGetShader(&pVertexShader, &pClassInstances, &NumClassInstances);
	_orig->VSSetShader(shader, &pClassInstances, NumClassInstances);
	mTracker.RecordShader(Stage::VS, shader, NumClassInstances);

	for (i = 0; i < NumClassInstances; i++)
		pClassInstances[i].Release();

	return pVertexShader;
}

ID3D11PixelShader* xxmi::d3d11::D3D11Context::SwitchPSShader(ID3D11PixelShader *shader)
{

	ID3D11PixelShader *pPixelShader;
	ID3D11ClassInstance *pClassInstances;
	UINT NumClassInstances = 0, i;

	// We can possibly save the need to get the current shader by saving the ClassInstances
	_orig->PSGetShader(&pPixelShader, &pClassInstances, &NumClassInstances);
	_orig->PSSetShader(shader, &pClassInstances, NumClassInstances);
	mTracker.RecordShader(Stage::PS, shader, NumClassInstances);

	for (i = 0; i < NumClassInstances; i++)
		pClassInstances[i].Release();

	return pPixelShader;
}

#define ENABLE_LEGACY_FILTERS 1
void xxmi::d3d11::D3D11Context::ProcessShaderOverride(ShaderOverride *shaderOverride, bool isPixelShader, DrawContext *data)
{
	bool use_orig = false;

	LogDebug("  override found for shader\n");

	// We really want to start deprecating all the old filters and switch
	// to using the command list for much greater flexibility. This if()
	// will be optimised out by the compiler, but is here to remind anyone
	// looking at this that we don't want to extend this code further.
	if (ENABLE_LEGACY_FILTERS) {
		// Deprecated: The texture filtering support in the command
		// list can match oD for the depth buffer, which will return
		// negative zero -0.0 if no depth buffer is assigned.
		if (shaderOverride->depth_filter != DepthBufferFilter::NONE) {
			ID3D11DepthStencilView *pDepthStencilView = nullptr;

			pDepthStencilView = mTracker.DepthStencil();

			// Remember - we are NOT switching to the original shader when the condition is true
			if (shaderOverride->depth_filter == DepthBufferFilter::DEPTH_ACTIVE && !pDepthStencilView) {
				use_orig = true;
			}
			else if (shaderOverride->depth_filter == DepthBufferFilter::DEPTH_INACTIVE && pDepthStencilView) {
				use_orig = true;
			}

			// TODO: Add alternate filter type where the depth
			// buffer state is passed as an input to the shader
		}
	}

	RunCommandListInScope(mDevice, this, &shaderOverride->command_list, &data->call_info, false);

	if (ENABLE_LEGACY_FILTERS) {
		// Deprecated since the logic can be moved into the shaders with far more flexibility
		if (use_orig) {
			if (isPixelShader) {
				ShaderReplacementMap::iterator i = lookup_original_shader(mCurrentPixelShaderHandle);
				if (i != G->shaders_d3d11.mOriginalShaders.end())
					data->oldPixelShader = SwitchPSShader((ID3D11PixelShader*)i->second);
			}
			else {
				ShaderReplacementMap::iterator i = lookup_original_shader(mCurrentVertexShaderHandle);
				if (i != G->shaders_d3d11.mOriginalShaders.end())
					data->oldVertexShader = SwitchVSShader((ID3D11VertexShader*)i->second);
			}
		}
	}
}

// What phase (a) of DeferredShaderReplacement() hands on to the phases after it.
// The blob reference lets phase (b) copy the original bytecode without the lock:
// the map entry that owns it can be erased once the lock is released.
struct DeferredReplacementSnapshot {
	Microsoft::WRL::ComPtr<ID3DBlob> byte_code;
	UINT64 override_generation = 0;
	ShaderCacheConfig cache_config;

	// Set when this pass applies the result of a background analysis instead of reading the cache.
	// It owns the shader the worker created, so dropping the snapshot releases an unpublished one.
	std::optional<ShaderRegexJobResult> background_result;

	// Async mode only: the groups to link once the patch is published, so the links never outlive a dropped patch.
	vector<uint32_t> deferred_links;

	// What a background job creates its shader with, set by DeferredShaderReplacement().
	ID3D11Device *device = nullptr;
	ShaderCreateFn create_shader = nullptr;
};

// Gives the background job the stage's Create*Shader behind a plain function pointer.
template <class ID3D11Shader,
	HRESULT (__stdcall ID3D11Device::*CreateShader)(const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11Shader**)
>
static HRESULT create_stage_shader(ID3D11Device *device, const void *bytecode, SIZE_T size,
		ID3D11ClassLinkage *linkage, ID3D11DeviceChild **shader)
{
	ID3D11Shader *created = nullptr;
	HRESULT hr = (device->*CreateShader)(bytecode, size, linkage, &created);

	*shader = created;
	return hr;
}

static UINT64 current_regex_rules_serial()
{
	std::shared_ptr<const ShaderRegexRules> rules = shader_regex_rules_snapshot();

	return rules ? rules->serial : 0;
}

// Takes the result of the shader's background analysis, if one was posted.
// Returns false while the job is still running, so the original shader stays bound.
// A result from before a reload is dropped, which sends the shader through a fresh analysis.
static bool collect_background_result(OriginalShaderInfo *orig_info, DeferredReplacementSnapshot *snapshot)
{
	ShaderRegexJobResult result;

	if (!orig_info->regex_job)
		return true;

	if (!orig_info->regex_job->Ready())
		return false;

	// A finished result over the frame budget waits like a running job.
	if (!G->async_apply_budget.begin())
		return false;

	auto status = orig_info->regex_job->Take(current_regex_rules_serial(), &result);

	orig_info->regex_job.reset();
	if (status == ShaderRegexJobSlot::TakeStatus::TAKEN)
		snapshot->background_result = std::move(result);

	return true;
}

// Phase (a), under mCriticalSection:
// claims the shader and copies what the lock-free phase needs.
static bool snapshot_deferred_replacement(ID3D11DeviceChild *shader, DeferredReplacementSnapshot *snapshot)
{
	// Faster than catching an out_of_range exception from .at():
	ShaderReloadMap::iterator orig_info_i = lookup_reloaded_shader(shader);
	if (orig_info_i == G->shaders_d3d11.mReloadedShaders.end())
		return false;
	OriginalShaderInfo *orig_info = &orig_info_i->second;

	if (!orig_info->deferred_replacement_candidate || orig_info->deferred_replacement_processed)
		return false;

	if (!collect_background_result(orig_info, snapshot))
		return false;

	// Remember that we have analysed this one so we don't check it again
	// (until config reload) regardless of whether we patch it or not:
	orig_info->deferred_replacement_processed = true;

	snapshot->byte_code = orig_info->byteCode;
	snapshot->override_generation = G->shaders_d3d11.shader_override_generation;
	snapshot->cache_config = shader_cache_config_snapshot();

	return true;
}

// Preserve the original bytecode in the ShaderBytecodeRecord ledger so the async pre-deferred analysis workers and frame analysis can get it back later,
// even after the regex cache generation is wiped.
// The ledger deduplicates by (stage, hash),
// so a re-analysis after a generation change just bumps the record's access count.
// It is not keyed by the ShaderRegex generation, so a result dropped as stale leaves nothing wrong behind:
static void save_original_bytecode(const DeferredReplacementSnapshot &snapshot, UINT64 hash, const wchar_t *shader_type)
{
	const uint8_t *raw = (const uint8_t *)snapshot.byte_code->GetBufferPointer();
	std::vector<uint8_t> original_bytecode(raw, raw + snapshot.byte_code->GetBufferSize());

	shader_bytecode_record_save(snapshot.cache_config, hash, shader_type, &original_bytecode);
}

// Phase (b), without the global lock:
// the store and the ledger have their own mutexes and read only the snapshot, never G.
static ShaderRegexCacheHit read_deferred_replacement(const DeferredReplacementSnapshot &snapshot, UINT64 hash, const wchar_t *shader_type)
{
	ShaderRegexCacheHit hit = read_shader_regex_cache(snapshot.cache_config, hash, shader_type);

	if (hit.verdict == ShaderRegexCache::NO_CACHE)
		save_original_bytecode(snapshot, hash, shader_type);

	return hit;
}

// Phases (c) and (e), under mCriticalSection again:
// returns the shader's info only if nothing that phase (b) depended on has changed.
// A reload clears deferred_replacement_processed and bumps the generation,
// and can erase or recreate the map entry, so look it up afresh instead of keeping a pointer across the unlocked gap.
static OriginalShaderInfo *recheck_deferred_replacement(ID3D11DeviceChild *shader, const DeferredReplacementSnapshot &snapshot)
{
	ShaderReloadMap::iterator orig_info_i = lookup_reloaded_shader(shader);
	if (orig_info_i == G->shaders_d3d11.mReloadedShaders.end())
		return nullptr;
	OriginalShaderInfo *orig_info = &orig_info_i->second;

	if (!orig_info->deferred_replacement_processed || orig_info->byteCode != snapshot.byte_code.Get())
		return nullptr;

	if (snapshot.override_generation != G->shaders_d3d11.shader_override_generation
	 || snapshot.cache_config.regex_hash != shader_regex_hash) {
		// The generation also moves when another shader links a new override, which is no reason to give this one up for good,
		// so let the next draw try again:
		orig_info->deferred_replacement_processed = false;
		return nullptr;
	}

	return orig_info;
}

// The part of an analysis that needs the lock and no disassembly:
// finds the shader model and links the groups that have no patterns.
// Returns true when a group with patterns is left, so the disassembly is needed.
static bool prepare_deferred_analysis(OriginalShaderInfo *orig_info, UINT64 hash, const wchar_t *shader_type)
{
	bool decompilation_required = false;

	// Detect shader model
	auto it = G->shaders.mShaderModelCache.find(hash);
	if (it != G->shaders.mShaderModelCache.end()) {
		orig_info->shaderModel = it->second.shaderModel;
		LogDebug("%S %016I64x shader model %s is loaded from cache.\n", shader_type, hash, orig_info->shaderModel.c_str());
	}
	else {
		if (orig_info->shaderModel == "bin") {
			// Get shader model from bytecode.
			if (!get_shader_model_from_bytecode(orig_info->byteCode->GetBufferPointer(), orig_info->byteCode->GetBufferSize(), &orig_info->shaderModel)) {
				LogWarning("%S %016I64x shader model detection from bytecode failed; skipping ShaderRegex processing\n", shader_type, hash);
				return false;
			}
			// Store shader model in cache.
			G->shaders.mShaderModelCache.emplace(hash, ShaderModelCacheEntry{ orig_info->shaderModel });
			LogDebug("%S %016I64x shader model %s detected from bytecode.\n", shader_type, hash, orig_info->shaderModel.c_str());
		}
	}

	// Process ShaderRegex sections that don't require bytecode decompilation.
	link_shader_regex_groups_without_patterns(shader_type, &orig_info->shaderModel, hash, &decompilation_required);

	// Skip disassemble entirely if there are no matching ShaderRegex with Patterns found.
	if (!decompilation_required) {
		LogDebug("%S %016I64x disassembly skipped: no matching ShaderRegex with Patterns found for %s.\n", shader_type, hash, orig_info->shaderModel.c_str());
		return false;
	}

	return true;
}

// The analysis half of a cache miss: disassemble, apply the ShaderRegex groups and assemble the result.
// Returns true with patched_bytecode filled when the shader was patched.
static bool analyse_deferred_shader(OriginalShaderInfo *orig_info, UINT64 hash, const wchar_t *shader_type,
		wstring *tagline, vector<byte_t> *patched_bytecode)
{
	string asm_text;
	vector<char> asm_vector;
	bool patch_regex = false;
	bool had_error = false;
	HRESULT hr;

	if (!prepare_deferred_analysis(orig_info, hash, shader_type))
		return false;

	asm_text = BinaryToAsmText(
		orig_info->byteCode->GetBufferPointer(),
		orig_info->byteCode->GetBufferSize(),
		G->shaders.patch_cb_offsets,
		G->shaders.disassemble_undecipherable_custom_data);

	if (asm_text.empty())
		return false;

	// Apply patches from ShaderRegex with Patterns (and Templates).
	try {
		patch_regex = apply_shader_regex_groups(&asm_text, shader_type, &orig_info->shaderModel, hash, tagline, true, &had_error);
	} catch (...) {
		LogWarning("Exception while applying ShaderRegex patches to %S %016I64x\n", shader_type, hash);
		return false;
	}

	if (!patch_regex) {
		LogDebug("ShaderRegex patches did not change %S %016I64x\n", shader_type, hash);
		return false;
	}

	// No longer logging this since we can output to ShaderFixes via hunting if marking_actions = regex,
	// or it could be disassembled from the regex cache with cmd_Decompiler.
	// LogInfo("Patched Shader:\n%s\n", asm_text.c_str());

	asm_vector.assign(asm_text.begin(), asm_text.end());

	try {
		vector<AssemblerParseError> parse_errors;
		hr = AssembleFluganWithSignatureParsing(&asm_vector, patched_bytecode, &parse_errors);
		if (FAILED(hr)) {
			LogOverlayW(LOG_WARNING, L"Assembling ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n",
					hash, shader_type, hr);
			return false;
		}
		// Parse errors are currently being treated as non-fatal on creation time replacement and ShaderRegex for backwards compatibility,
		// (live shader reload is fatal).
		for (auto &parse_error : parse_errors)
			LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: %S\n",
					hash, shader_type, tagline->c_str(), parse_error.what());

		// A dropped line makes the bytecode a partial patch:
		// caching it would make every later run trust it.
		if (!parse_errors.empty()) {
			log_shader_regex_not_cached(hash, shader_type, *tagline);
			return true;
		}
	} catch (const exception &e) {
		LogOverlayW(LOG_WARNING, L"Error assembling ShaderRegex patched %016I64x-%ls\n%ls\n%S\n",
				hash, shader_type, tagline->c_str(), e.what());
		return false;
	}

	// The meta was not saved either, so the bin has no record to belong to.
	if (!had_error)
		save_shader_regex_cache_bin(hash, shader_type, patched_bytecode);

	return true;
}

// Hands the disassembly, matching and assembly to the background worker.
// The original shader stays bound until the result is collected.
// The shader is marked unprocessed again so that phase (a) keeps checking on it every draw,
// and regex_job stops it being posted twice.
static void start_background_analysis(OriginalShaderInfo *orig_info, const DeferredReplacementSnapshot &snapshot,
		UINT64 hash, const wchar_t *shader_type, std::shared_ptr<const ShaderRegexRules> rules)
{
	ShaderRegexJobInput input;
	const uint8_t *raw;

	if (!prepare_deferred_analysis(orig_info, hash, shader_type))
		return;

	raw = (const uint8_t *)orig_info->byteCode->GetBufferPointer();
	input.bytecode.assign(raw, raw + orig_info->byteCode->GetBufferSize());
	input.hash = hash;
	input.shader_type = shader_type;
	input.shader_model = orig_info->shaderModel;
	input.patch_cb_offsets = G->shaders.patch_cb_offsets;
	input.disassemble_undecipherable_custom_data = G->shaders.disassemble_undecipherable_custom_data;
	input.rules = std::move(rules);
	input.device = snapshot.device;
	input.linkage = orig_info->linkage;
	input.create_shader = snapshot.create_shader;

	orig_info->regex_job = post_shader_regex_job(std::move(input));
	orig_info->deferred_replacement_processed = false;
}

// Does what the matching and cache writes of analyse_deferred_shader() would have done on this thread,
// from a result the worker computed.
// Returns true when the result holds the shader the worker created.
// The links of a patched result wait for publish_deferred_replacement():
// until the patch is bound, the original shader would run the groups' command lists meant for the patched one.
// The same holds for a cache hit in async mode.
static bool apply_background_result(ShaderRegexJobResult *result, UINT64 hash, const wchar_t *shader_type, wstring *tagline)
{
	if (!result->analysed)
		return false;

	tagline->append(result->tagline);
	if (result->had_error)
		log_shader_regex_error_not_cached(hash, shader_type, *tagline);
	else
		save_shader_regex_cache_meta(hash, shader_type, &result->match_ids, result->patched, &result->asm_text, tagline);

	if (!result->patched) {
		link_shader_regex_matches(result->match_ids, hash);
		return false;
	}

	if (result->bytecode.empty())
		return false;

	if (result->cacheable)
		save_shader_regex_cache_bin(hash, shader_type, &result->bytecode);

	// A failed creation was logged on the worker.
	return result->shader != nullptr;
}

// Turns the cache verdict into replacement bytecode, linking the matched groups now in sync mode, or at publish in async mode.
// Returns true when patched_bytecode holds a shader to create, or a background result holds a created one.
// A background result arrives as a miss, because the cache is not read for it.
static bool resolve_deferred_bytecode(OriginalShaderInfo *orig_info, ShaderRegexCacheHit *hit, DeferredReplacementSnapshot *snapshot,
		UINT64 hash, const wchar_t *shader_type, wstring *tagline, vector<byte_t> *patched_bytecode)
{
	switch (hit->verdict) {
	case ShaderRegexCache::NO_MATCH:
		return false;
	case ShaderRegexCache::MATCH:
		link_shader_regex_cache_hit(*hit, hash, shader_type, tagline);
		LogDebug("Loaded %S %016I64x command list from ShaderRegex cache\n", shader_type, hash);
		return false;
	case ShaderRegexCache::PATCH: {
		const bool async_regex = G->shaders.async_shader_regex;

		link_shader_regex_cache_hit(*hit, hash, shader_type, tagline, !async_regex);
		LogDebug("Loaded %S %016I64x bytecode from ShaderRegex cache\n", shader_type, hash);

		if (async_regex)
			snapshot->deferred_links = std::move(hit->match_ids);

		*patched_bytecode = std::move(hit->bytecode);
		return true;
	}
	case ShaderRegexCache::NO_CACHE:
		if (snapshot->background_result) {
			if (!apply_background_result(&*snapshot->background_result, hash, shader_type, tagline))
				return false;

			snapshot->deferred_links = std::move(snapshot->background_result->match_ids);
			return true;
		}

		LogDebug("Performing deferred shader analysis on %S %016I64x (cache miss, reason %d)...\n",
				shader_type, hash, (int)hit->reason);
		// No rules are published until a config has loaded: the job would have nothing to match, so analyse here instead.
		if (G->shaders.async_shader_regex) {
			auto rules = shader_regex_rules_snapshot();
			if (rules) {
				start_background_analysis(orig_info, *snapshot, hash, shader_type, std::move(rules));
				return false;
			}
		}
		return analyse_deferred_shader(orig_info, hash, shader_type, tagline, patched_bytecode);
	}

	return false;
}

// RevertMissingShaders leaves the original shader in the replacement slot, holding its own reference.
// That is not a published patch, so a created replacement may overwrite it.
static bool is_reverted_replacement(const OriginalShaderInfo *orig_info, ID3D11DeviceChild *shader)
{
	ShaderReplacementMap::iterator original = lookup_original_shader(shader);

	return original != G->shaders_d3d11.mOriginalShaders.end()
		&& orig_info->replacement == original->second;
}

// Phase (e), under mCriticalSection:
// installs the shader created without the lock, or releases it when the recheck fails.
// Returns the shader to bind, or nullptr when the result was dropped.
static ID3D11DeviceChild *publish_deferred_replacement(ID3D11DeviceChild *shader, const DeferredReplacementSnapshot &snapshot,
		ID3D11DeviceChild *created, const wstring &tagline, UINT64 hash, const wchar_t *shader_type)
{
	OriginalShaderInfo *orig_info = recheck_deferred_replacement(shader, snapshot);

	if (!orig_info) {
		LogInfo("%S %016I64x shader was released or reloaded during replacement creation, dropping ours\n", shader_type, hash);
		created->Release();
		return nullptr;
	}

	// Another thread (e.g. a shader reload) published a patch while we were unlocked:
	// keep it rather than overwrite it.
	// The map keeps owning that reference, as it does for ours below.
	if (orig_info->replacement && !is_reverted_replacement(orig_info, shader)) {
		created->Release();

		// A config reload clears the links but keeps the patch it made, so reanalysis lands here:
		// relink for that regex patch, but not for a ShaderFixes shader, which ends candidacy.
		if (orig_info->deferred_replacement_candidate)
			link_shader_regex_matches(snapshot.deferred_links, hash);

		return orig_info->replacement;
	}

	// Drop the reference RevertMissingShaders took on the original: the map will own ours instead.
	if (orig_info->replacement)
		orig_info->replacement->Release();

	// Update replacement map so we don't have to repeat this process.
	// Not updating the bytecode in the replaced shader map:
	// we do that elsewhere, but I think that is a bug.
	// Need to untangle that first.
	orig_info->replacement = created;
	orig_info->infoText = tagline;

	link_shader_regex_matches(snapshot.deferred_links, hash);

	return created;
}

// This function will run the ShaderRegex engine to automatically patch shaders
// on the fly and/or insert command lists on the fly. This may seem like a
// slightly unusual place to run this, but the reason is because of another
// upcoming feature that may decide to patch shaders at the last possible
// moment once the pipeline state is known, and this is the best point to do
// that. Later we can look into running the ShaderRegex engine earlier (at
// least on initial load when not hunting), but for now to keep things simpler
// we will do all the auto patching from one place.
//
// We do want to avoid replacing a shader that has already been replaced from
// ShaderFixes, either at shader creation time, or dynamically by the
// mReloadedShaders map - user replaced shaders should always take priority
// over automatically replaced shaders.
template <class ID3D11Shader,
	void (__stdcall ID3D11DeviceContext::*GetShaderVS2013BUGWORKAROUND)(ID3D11Shader**, ID3D11ClassInstance**, UINT*),
	void (__stdcall ID3D11DeviceContext::*SetShaderVS2013BUGWORKAROUND)(ID3D11Shader*, ID3D11ClassInstance*const*, UINT),
	HRESULT (__stdcall ID3D11Device::*CreateShader)(const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11Shader**)
>
void xxmi::d3d11::D3D11Context::DeferredShaderReplacement(ID3D11DeviceChild *shader, UINT64 hash, const wchar_t *shader_type)
{
	ID3D11Shader *orig_shader = nullptr, *patched_shader = nullptr;
	ID3D11ClassLinkage *linkage = nullptr;
	ID3D11ClassInstance *class_instances[256];
	OriginalShaderInfo *orig_info = nullptr;
	UINT num_instances = 0;
	HRESULT hr;
	unsigned i;
	wstring tagline(L"//");
	vector<byte_t> patched_bytecode;
	DeferredReplacementSnapshot snapshot;

	snapshot.device = mOrigDevice1;
	snapshot.create_shader = &create_stage_shader<ID3D11Shader, CreateShader>;

	// Phase (a)
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	const bool wanted = snapshot_deferred_replacement(shader, &snapshot);
	LeaveCriticalSection(&G->locks.mCriticalSection);
	if (!wanted)
		return;

	// Phase (b)
	ShaderRegexCacheHit hit;
	if (!snapshot.background_result)
		hit = read_deferred_replacement(snapshot, hash, shader_type);

	// Phase (c)
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	orig_info = recheck_deferred_replacement(shader, snapshot);
	if (!orig_info || !resolve_deferred_bytecode(orig_info, &hit, &snapshot, hash, shader_type, &tagline, &patched_bytecode)) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return;
	}

	// Phase (c) resolve_deferred_bytecode() stays under the lock:
	// it reads and links shader_regex_groups, which a config reload can clear,
	// and writes mShaderModelCache.
	// Both surviving paths converge here deliberately:
	// the cache-PATCH case brings the bytecode read from the blob,
	// and the analysis case brings the freshly assembled bytecode.
	// So the bind logic below is shared rather than duplicated per verdict.

	// Linking our own ShaderOverride bumped the generation in sync mode: take it again while still locked,
	// so the publish recheck only reacts to a reload that happens while we are unlocked.
	snapshot.override_generation = G->shaders_d3d11.shader_override_generation;

	// A background result brings the shader its worker created, which publishing then takes over.
	if (snapshot.background_result) {
		patched_shader = static_cast<ID3D11Shader*>(snapshot.background_result->shader.Detach());
		LeaveCriticalSection(&G->locks.mCriticalSection);
	} else {
		// Phase (d): the driver call can be slow and Create* is free-threaded (mOrigDevice1 is the unwrapped device),
		// so make it without the global lock.
		// The linkage is referenced: another thread can release the map entry while we are unlocked.
		linkage = orig_info->linkage;
		if (linkage)
			linkage->AddRef();
		LeaveCriticalSection(&G->locks.mCriticalSection);

		hr = (mOrigDevice1->*CreateShader)(patched_bytecode.data(), patched_bytecode.size(),
				linkage, &patched_shader);
		if (linkage)
			linkage->Release();
		if (FAILED(hr)) {
			log_shader_regex_create_failed(hash, shader_type, hr);
			return;
		}
	}

	// Phase (e)
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	CleanupShaderMaps(patched_shader);
	patched_shader = static_cast<ID3D11Shader*>(publish_deferred_replacement(shader, snapshot, patched_shader, tagline, hash, shader_type));

	// Now that we've finished updating our data structures we can drop the
	// critical section before calling into DirectX to bind the replacement
	// shader. This was necessary to avoid a deadlock with the resource
	// release tracker, but that now uses a different lock.
	LeaveCriticalSection(&G->locks.mCriticalSection);
	if (!patched_shader)
		return;

	// And bind the replaced shader in time for this draw call:
	// VSBUGWORKAROUND: VS2013 toolchain has a bug that mistakes a member
	// pointer called "SetShader" for the SetShader we have in
	// D3D11Context, even though the member pointer we were passed very
	// clearly points to a member function of ID3D11DeviceContext. VS2015
	// toolchain does not suffer from this bug.
	(_orig->*GetShaderVS2013BUGWORKAROUND)(&orig_shader, class_instances, &num_instances);
	(_orig->*SetShaderVS2013BUGWORKAROUND)(patched_shader, class_instances, num_instances);
	mTracker.RecordShader(ShaderStage<ID3D11Shader>(), patched_shader, num_instances);
	if (orig_shader)
		orig_shader->Release();
	for (i = 0; i < num_instances; i++) {
		if (class_instances[i])
			class_instances[i]->Release();
	}
}

void xxmi::d3d11::D3D11Context::DeferredShaderReplacementBeforeDraw()
{
	Profiling::State profiling_state;

	if (shader_regex_groups.empty())
		return;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	if (mCurrentVertexShaderHandle) {
		DeferredShaderReplacement<ID3D11VertexShader,
			&ID3D11DeviceContext::VSGetShader,
			&ID3D11DeviceContext::VSSetShader,
			&ID3D11Device::CreateVertexShader>
			(mCurrentVertexShaderHandle, mCurrentVertexShader, L"vs");
	}
	if (mCurrentHullShaderHandle) {
		DeferredShaderReplacement<ID3D11HullShader,
			&ID3D11DeviceContext::HSGetShader,
			&ID3D11DeviceContext::HSSetShader,
			&ID3D11Device::CreateHullShader>
			(mCurrentHullShaderHandle, mCurrentHullShader, L"hs");
	}
	if (mCurrentDomainShaderHandle) {
		DeferredShaderReplacement<ID3D11DomainShader,
			&ID3D11DeviceContext::DSGetShader,
			&ID3D11DeviceContext::DSSetShader,
			&ID3D11Device::CreateDomainShader>
			(mCurrentDomainShaderHandle, mCurrentDomainShader, L"ds");
	}
	if (mCurrentGeometryShaderHandle) {
		DeferredShaderReplacement<ID3D11GeometryShader,
			&ID3D11DeviceContext::GSGetShader,
			&ID3D11DeviceContext::GSSetShader,
			&ID3D11Device::CreateGeometryShader>
			(mCurrentGeometryShaderHandle, mCurrentGeometryShader, L"gs");
	}
	if (mCurrentPixelShaderHandle) {
		DeferredShaderReplacement<ID3D11PixelShader,
			&ID3D11DeviceContext::PSGetShader,
			&ID3D11DeviceContext::PSSetShader,
			&ID3D11Device::CreatePixelShader>
			(mCurrentPixelShaderHandle, mCurrentPixelShader, L"ps");
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::shaderregex_overhead);
}

void xxmi::d3d11::D3D11Context::DeferredShaderReplacementBeforeDispatch()
{
	if (shader_regex_groups.empty())
		return;

	if (!mCurrentComputeShaderHandle)
		return;

	DeferredShaderReplacement<ID3D11ComputeShader,
		&ID3D11DeviceContext::CSGetShader,
		&ID3D11DeviceContext::CSSetShader,
		&ID3D11Device::CreateComputeShader>
		(mCurrentComputeShaderHandle, mCurrentComputeShader, L"cs");
}
