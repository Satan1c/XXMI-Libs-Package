#include <d3d11_3.h>

#include "../D3D11Device.h"
#include "../../Common/log.h"
#include "../globals.h"
#include "../D3D11ScriptBackend.h"
#include "../Diagnostics/profiling.h"
#include "ShaderRegex.h"
#include "ShaderBytecodeRecord.h"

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
	ID3D11ClassInstance *class_instances[256];
	ShaderReloadMap::iterator orig_info_i;
	OriginalShaderInfo *orig_info = nullptr;
	UINT num_instances = 0;
	string asm_text;
	bool patch_regex = false;
	HRESULT hr;
	unsigned i;
	wstring tagline(L"//");
	vector<byte_t> patched_bytecode;
	vector<char> asm_vector;

	// cache_reason is only used on the NO_CACHE path,
	// where it distinguishes an ordinary cold miss from a disabled cache or a metadata file we could not use - all of which fall through to the same full analysis below,
	// but only one of which is worth noticing:
	ShaderRegexCacheFailureReason cache_reason = ShaderRegexCacheFailureReason::NONE;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// Faster than catching an out_of_range exception from .at():
	orig_info_i = lookup_reloaded_shader(shader);
	if (orig_info_i == G->shaders_d3d11.mReloadedShaders.end())
		goto out_drop;
	orig_info = &orig_info_i->second;

	if (!orig_info->deferred_replacement_candidate || orig_info->deferred_replacement_processed)
		goto out_drop;

	// Remember that we have analysed this one so we don't check it again
	// (until config reload) regardless of whether we patch it or not:
	orig_info->deferred_replacement_processed = true;

	switch (load_shader_regex_cache(hash, shader_type, &patched_bytecode, &tagline, &cache_reason)) {
	case ShaderRegexCache::NO_MATCH:
		goto out_drop;
	case ShaderRegexCache::MATCH:
		LogDebug("Loaded %S %016I64x command list from ShaderRegex cache\n", shader_type, hash);
		goto out_drop;
	case ShaderRegexCache::PATCH:
		LogDebug("Loaded %S %016I64x bytecode from ShaderRegex cache\n", shader_type, hash);
		break;
	case ShaderRegexCache::NO_CACHE:
		LogDebug("Performing deferred shader analysis on %S %016I64x (cache miss, reason %d)...\n",
				shader_type, hash, (int)cache_reason);

		// Preserve the original bytecode in the ShaderBytecodeRecord ledger so the async pre-deferred analysis workers and frame analysis can get it back later,
		// even after the regex cache generation is wiped.
		// The ledger deduplicates by (stage, hash),
		// so a re-analysis after a generation change just bumps the record's access count:
		{
			const uint8_t *raw = (const uint8_t *)orig_info->byteCode->GetBufferPointer();
			std::vector<uint8_t> original_bytecode(raw, raw + orig_info->byteCode->GetBufferSize());
			shader_bytecode_record_save(hash, shader_type, &original_bytecode);
		}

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
					goto out_drop;
				}
				// Store shader model in cache.
				G->shaders.mShaderModelCache.emplace(hash, ShaderModelCacheEntry{ orig_info->shaderModel });
				LogDebug("%S %016I64x shader model %s detected from bytecode.\n", shader_type, hash, orig_info->shaderModel.c_str());
			}
		}

		bool decompilation_required = false;

		// Process ShaderRegex sections that don't require bytecode decompilation.
		link_shader_regex_groups_without_patterns(shader_type, &orig_info->shaderModel, hash, &decompilation_required);

		// Skip disassemble entirely if there are no matching ShaderRegex with Patterns found.
		if (!decompilation_required) {
			LogDebug("%S %016I64x disassembly skipped: no matching ShaderRegex with Patterns found for %s.\n", shader_type, hash, orig_info->shaderModel.c_str());
			goto out_drop;
		}

		asm_text = BinaryToAsmText(
			orig_info->byteCode->GetBufferPointer(),
			orig_info->byteCode->GetBufferSize(),
			G->shaders.patch_cb_offsets,
			G->shaders.disassemble_undecipherable_custom_data);

		if (asm_text.empty())
			goto out_drop;

		// Apply patches from ShaderRegex with Patterns (and Templates).
		try {
			patch_regex = apply_shader_regex_groups(&asm_text, shader_type, &orig_info->shaderModel, hash, &tagline);
		} catch (...) {
			LogWarning("Exception while applying ShaderRegex patches to %S %016I64x\n", shader_type, hash);
			goto out_drop;
		}

		if (!patch_regex) {
			LogDebug("ShaderRegex patches did not change %S %016I64x\n", shader_type, hash);
			goto out_drop;
		}

		// No longer logging this since we can output to ShaderFixes
		// via hunting if marking_actions = regex, or it could be
		// disassembled from the regex cache with cmd_Decompiler
		// LogInfo("Patched Shader:\n%s\n", asm_text.c_str());

		asm_vector.assign(asm_text.begin(), asm_text.end());

		try {
			vector<AssemblerParseError> parse_errors;
			hr = AssembleFluganWithSignatureParsing(&asm_vector, &patched_bytecode, &parse_errors);
			if (FAILED(hr)) {
				LogOverlayW(LOG_WARNING, L"Assembling ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n",
						hash, shader_type, hr);
				goto out_drop;
			}
			// Parse errors are currently being treated as non-fatal on
			// creation time replacement and ShaderRegex for backwards
			// compatibility (live shader reload is fatal).
			for (auto &parse_error : parse_errors)
				LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: %S\n",
						hash, shader_type, tagline.c_str(), parse_error.what());
		} catch (const exception &e) {
			LogOverlayW(LOG_WARNING, L"Error assembling ShaderRegex patched %016I64x-%ls\n%ls\n%S\n",
					hash, shader_type, tagline.c_str(), e.what());
			goto out_drop;
		}

		save_shader_regex_cache_bin(hash, shader_type, &patched_bytecode);
	}

	// Both surviving paths converge here deliberately:
	// the cache-PATCH case breaks out of the switch above with patched_bytecode already filled from the blob,
	// and the analysis case falls through the end of the block.
	// So the bind logic below is shared rather than duplicated per verdict.
	hr = (mOrigDevice1->*CreateShader)(patched_bytecode.data(), patched_bytecode.size(),
			orig_info->linkage, &patched_shader);
	CleanupShaderMaps(patched_shader);
	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Creating ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n",
				hash, shader_type, hr);
		goto out_drop;
	}

	// Update replacement map so we don't have to repeat this process.
	// Not updating the bytecode in the replaced shader map - we do that
	// elsewhere, but I think that is a bug. Need to untangle that first.
	if (orig_info->replacement)
		orig_info->replacement->Release();
	orig_info->replacement = patched_shader;
	orig_info->infoText = tagline;

	// Now that we've finished updating our data structures we can drop the
	// critical section before calling into DirectX to bind the replacement
	// shader. This was necessary to avoid a deadlock with the resource
	// release tracker, but that now uses a different lock.
	LeaveCriticalSection(&G->locks.mCriticalSection);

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
	return;

out_drop:
	LeaveCriticalSection(&G->locks.mCriticalSection);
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
