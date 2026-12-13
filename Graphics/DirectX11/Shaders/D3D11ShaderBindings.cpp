#include <d3d11_3.h>

#include "../D3D11Device.h"
#include "../../Common/log.h"
#include "../globals.h"
#include "../D3D11ScriptBackend.h"
#include "../Diagnostics/profiling.h"
#include "ShaderRegex.h"
#include "../State/D3D11StateTracker.h"

void xxmi::d3d11::D3D11Context::ResolveShaderOverride(BoundShaderOverride *bound, UINT64 hash)
{
	// Read before the lookup: if the map changes in between,
	// the next draw sees a newer generation and resolves again.
	bound->generation = G->shaders_d3d11.shader_override_generation;
	bound->override = nullptr;

	if (!G->shaders_d3d11.mShaderOverrideMap.empty()) {
		ShaderOverrideMap::iterator i = lookup_shaderoverride(hash);
		if (i != G->shaders_d3d11.mShaderOverrideMap.end())
			bound->override = &i->second;
	}
}

ShaderOverride* xxmi::d3d11::D3D11Context::GetBoundShaderOverride(BoundShaderOverride &bound, UINT64 hash)
{
	if (bound.generation != G->shaders_d3d11.shader_override_generation)
		ResolveShaderOverride(&bound, hash);

	return bound.override;
}

// SetShader runs on every state change and consecutive draws mostly set the same shader,
// so each stage remembers its last lookup.
// The result is a copy of the replacement pointer, not an iterator, so an erase cannot leave it dangling.
static ID3D11DeviceChild *lookup_replacement_cached(ID3D11DeviceChild *shader, ReloadedShaderCache *cache)
{
	// Read before the lookup: if the map changes in between,
	// the next call sees a newer generation and looks up again.
	UINT64 generation = G->shaders_d3d11.reloaded_shader_generation.load(std::memory_order_acquire);

	if (cache->shader == shader && cache->generation == generation) {
		if (Profiling::mode == Profiling::Mode::SUMMARY)
			Profiling::shader_reload_cache_hits++;
		return cache->replacement;
	}

	ShaderReloadMap::iterator it = lookup_reloaded_shader(shader);

	cache->shader = shader;
	cache->generation = generation;
	cache->replacement = (it != G->shaders_d3d11.mReloadedShaders.end()) ? it->second.replacement : nullptr;
	return cache->replacement;
}

// C++ function template of common code shared by all XXSetShader functions:
template <class ID3D11Shader,
	 void (__stdcall ID3D11DeviceContext::*OrigSetShader)(THIS_
			 ID3D11Shader *pShader,
			 ID3D11ClassInstance *const *ppClassInstances,
			 UINT NumClassInstances)
	 >
STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::SetShader(THIS_
	/* [annotation] */
	__in_opt ID3D11Shader *pShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances) ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances,
	std::set<UINT64> *visitedShaders,
	UINT64 selectedShader,
	UINT64 *currentShaderHash,
	ID3D11Shader **currentShaderHandle,
	BoundShaderOverride *currentShaderOverride)
{
	ID3D11Shader *repl_shader = pShader;

	// Always update the current shader handle no matter what so we can
	// reliably check if a shader of a given type is bound and for certain
	// types of old style filtering:
	*currentShaderHandle = pShader;

	if (pShader) {
		// Store as current shader. Need to do this even while
		// not hunting for ShaderOverride section in BeforeDraw
		// We also set the current shader hash, but as an optimization,
		// we skip the lookup if there are no ShaderOverride The
		// lookup/find takes measurable amounts of CPU time.
		//
		// grumble grumble this optimisation caught me out *TWICE* grumble grumble -DSS
		if (!G->shaders_d3d11.mShaderOverrideMap.empty() || !shader_regex_groups.empty() || (G->hunting.hunting == HUNTING_MODE_ENABLED)) {
			ShaderMap::iterator i = lookup_shader_hash(pShader);
			if (i != G->shaders_d3d11.mShaders.end()) {
				*currentShaderHash = i->second;
				LogDebug("  shader found: handle = %p, hash = %016I64x\n", *currentShaderHandle, *currentShaderHash);

				if ((G->hunting.hunting == HUNTING_MODE_ENABLED) && visitedShaders) {
					EnterCriticalSectionPretty(&G->locks.mCriticalSection);
					visitedShaders->insert(i->second);
					LeaveCriticalSection(&G->locks.mCriticalSection);
				}
			}
			else
				LogDebug("  shader %p not found\n", pShader);
		} else {
			// Not accurate, but if we have a bug where we
			// reference this at least make sure we don't use the
			// *wrong* hash
			*currentShaderHash = 0;
		}

		// If the shader has been live reloaded from ShaderFixes, use the new one
		// No longer conditional on G->hunting.hunting now that hunting may be soft enabled via key binding
		ID3D11DeviceChild *replacement = lookup_replacement_cached(pShader, &currentShaderOverride->reloaded);
		if (replacement != nullptr) {
			LogDebug("  shader replaced by: %p\n", replacement);

			// It might make sense to Release() the original shader, to recover memory on GPU
			//   -Bo3b
			// No - we're already not incrementing the refcount since we don't bind it, and if we
			// released the original it would mean the game has an invalid pointer and can crash.
			// I wouldn't worry too much about GPU memory usage beyond leaks - the driver has a
			// full virtual memory system and can swap rarely used resources out to system memory.
			// If we did want to do better here we could return a wrapper object when the game
			// creates the original shader, and manage original/replaced/reverted/etc from there.
			//   -DSS
			repl_shader = (ID3D11Shader*)replacement;
		}

		if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
			// Replacement map.
			if (G->hunting.marking_mode == MarkingMode::ORIGINAL || !G->hunting.fix_enabled) {
				ShaderReplacementMap::iterator j = lookup_original_shader(pShader);
				if ((selectedShader == *currentShaderHash || !G->hunting.fix_enabled) && j != G->shaders_d3d11.mOriginalShaders.end()) {
					repl_shader = (ID3D11Shader*)j->second;
				}
			}
		}

	} else {
		*currentShaderHash = 0;
	}

	ResolveShaderOverride(currentShaderOverride, *currentShaderHash);

	// Call through to original XXSetShader, but pShader may have been replaced.
	(_orig->*OrigSetShader)(repl_shader, ppClassInstances, NumClassInstances);
	mTracker.RecordShader(ShaderStage<ID3D11Shader>(), repl_shader, NumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSSetShader(THIS_
	/* [annotation] */
	__in_opt  ID3D11ComputeShader *pComputeShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances)  ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11ComputeShader, &ID3D11DeviceContext::CSSetShader>
		(pComputeShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedComputeShaders,
		 G->hunting.mSelectedComputeShader,
		 &mCurrentComputeShader,
		 &mCurrentComputeShaderHandle,
		 &mComputeShaderOverride);
}

template <void (__stdcall ID3D11DeviceContext::*OrigSetShaderResources)(THIS_
		UINT StartSlot,
		UINT NumViews,
		ID3D11ShaderResourceView *const *ppShaderResourceViews)>
void xxmi::d3d11::D3D11Context::BindResources(Stage stage)
{
	if (!mDevice) {
		LogInfo("  error querying device. Can't set INI parameters texture.\n");
		return;
	}

	// Set constants from ini file if they exist
	if (mDevice->mIniResourceView && G->config.IniParamsReg >= 0) {
		LogDebug("  adding ini constants as texture to shader resources in slot %i.\n", G->config.IniParamsReg);

		(_orig->*OrigSetShaderResources)(G->config.IniParamsReg, 1, &mDevice->mIniResourceView);
		mTracker.RecordShaderResources(stage, G->config.IniParamsReg, 1, &mDevice->mIniResourceView);
	}
}

void xxmi::d3d11::D3D11Context::Bind3DMigotoResources()
{
	// Third generation of binding the stereo resources. We used to do this
	// in the SetShader calls, but that was problematic in certain games
	// like Akiba's Trip that would unbind all resources between then and
	// the following draw call. We then did this in the draw/dispatch
	// calls, which was very succesful, but cost a few percent CPU time
	// which can add up to a significant drop in framerate in CPU bound
	// games.
	//
	// Our new strategy is to bind them when the context is created, then
	// make sure that they stay bound in the SetShaderResource() calls. We
	// do this after the SetD3D11Device call because we need mDevice
	BindResources<&ID3D11DeviceContext::VSSetShaderResources>(Stage::VS);
	BindResources<&ID3D11DeviceContext::HSSetShaderResources>(Stage::HS);
	BindResources<&ID3D11DeviceContext::DSSetShaderResources>(Stage::DS);
	BindResources<&ID3D11DeviceContext::GSSetShaderResources>(Stage::GS);
	BindResources<&ID3D11DeviceContext::PSSetShaderResources>(Stage::PS);
	BindResources<&ID3D11DeviceContext::CSSetShaderResources>(Stage::CS);
}

void xxmi::d3d11::D3D11Context::InitIniParams()
{
	D3D11_MAPPED_SUBRESOURCE mappedResource;
	HRESULT hr;

	// Only the immediate context is allowed to perform [Constants]
	// initialisation, as otherwise creating a deferred context could
	// clobber any changes since then. The only exception I can think of is
	// if a deferred context is created before the immediate context, but
	// an immediate context will have to be created before the frame ends
	// to execute that deferred context, so the worst case is that a
	// deferred context may run for one frame without the constants command
	// list being run. This situation is unlikely, and even if it does
	// happen is unlikely to cause any issues in practice, so let's not try
	// to do anything heroic to deal with it.
	if (_orig->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
		LogInfo("BUG: InitIniParams called on a deferred context\n");
		DoubleBeepExit();
	}

	// The command list only changes ini params that are defined, but for
	// consistency we want all other ini params to be initialised as well:
	memset(G->config_d3d11.iniParams.data(), 0, sizeof(DirectX::XMFLOAT4) * G->config_d3d11.iniParams.size());

	// Update the IniParams resource on the GPU before executing the
	// [Constants] command list. This ensures that it does get updated,
	// even if the [Constants] command list doesn't initialise any IniParam
	// (to non-zero), and we do this first in case [Constants] runs any
	// custom shaders that may check IniParams. This is a bit wasteful
	// since in most cases we will update the resource twice in a row, and
	// the alternative is setting a flag to force update_params in the
	// [Constants] command list, but this is a cold path so a little extra
	// overhead won't matter and I don't want to forget about this if
	// further command list optimisations cause [Constants] to bail out
	// early and not consider update_params at all.
	if (mDevice->mIniTexture) {
		hr = _orig->Map(mDevice->mIniTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
		if (SUCCEEDED(hr)) {
			memcpy(mappedResource.pData, G->config_d3d11.iniParams.data(), sizeof(DirectX::XMFLOAT4) * G->config_d3d11.iniParams.size());
			_orig->Unmap(mDevice->mIniTexture, 0);
			Profiling::iniparams_updates++;
		} else {
			LogInfo("InitIniParams: Map failed\n");
		}
	}

	// The command list will take care of initialising any non-zero values:
	RunCommandList(mDevice, this, &G->runtime_d3d11.constants_command_list, nullptr, false);
	// We don't consider persistent globals set in the [Constants] pre
	// command list as making the user config file dirty, because this
	// command list includes the user config file's [Constants] itself.
	G->config.user_config_dirty = false;
	RunCommandList(mDevice, this, &G->runtime_d3d11.post_constants_command_list, nullptr, true);

	// Only want to run [Constants] on initial load and config reload. In
	// some games we see additional DirectX devices & contexts being
	// created (e.g. this happens in DOAXVV when displaying any news) and
	// we don't want to re-run Constants at that time since it may reset
	// variables and resources back to default.
	//
	// This may also happen in some game's init paths if they create some
	// throwaway devices (e.g. to probe the system's capabilities) or
	// potentially due to some overlays or other 3rd party tools. In most
	// of those cases running [Constants] once at launch still should be
	// the preferred option so that variables don't get reset unexpectedly,
	// though it is conceivable that in some cases we might want to reinit
	// custom resources, shaders, discard caches and re-run [Constants] at
	// that time. That could simplify cases where we create a custom
	// resource on one device and later need it on another (which we now do
	// through on-demand inter-device transfers - which has some
	// limitations), but I might wait until we have a proven need for that.
	G->runtime.constants_run = true;
}

// This function makes sure that the StereoParams and IniParams resources
// remain pinned whenever the game assigns shader resources:
template <void (__stdcall ID3D11DeviceContext::*OrigSetShaderResources)(THIS_
		UINT StartSlot,
		UINT NumViews,
		ID3D11ShaderResourceView *const *ppShaderResourceViews)>
void xxmi::d3d11::D3D11Context::SetShaderResources(Stage stage, UINT StartSlot, UINT NumViews,
		ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	ID3D11ShaderResourceView **override_srvs = nullptr;

	if (!mDevice)
		return;

	if (mDevice->mIniResourceView && G->config.IniParamsReg >= 0) {
		if (NumViews > G->config.IniParamsReg - StartSlot) {
			LogDebug("  Game attempted to unbind IniParams, pinning in slot %i\n", G->config.IniParamsReg);
			if (!override_srvs) {
				override_srvs = new ID3D11ShaderResourceView*[NumViews];
				memcpy(override_srvs, ppShaderResourceViews, sizeof(ID3D11ShaderResourceView*) * NumViews);
			}
			override_srvs[G->config.IniParamsReg - StartSlot] = mDevice->mIniResourceView;
		}
	}

	if (override_srvs) {
		(_orig->*OrigSetShaderResources)(StartSlot, NumViews, override_srvs);
		mTracker.RecordShaderResources(stage, StartSlot, NumViews, override_srvs);
		delete [] override_srvs;
	} else {
		(_orig->*OrigSetShaderResources)(StartSlot, NumViews, ppShaderResourceViews);
		mTracker.RecordShaderResources(stage, StartSlot, NumViews, ppShaderResourceViews);
	}
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSSetShader(THIS_
	/* [annotation] */
	__in_opt ID3D11VertexShader *pVertexShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances) ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11VertexShader, &ID3D11DeviceContext::VSSetShader>
		(pVertexShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedVertexShaders,
		 G->hunting.mSelectedVertexShader,
		 &mCurrentVertexShader,
		 &mCurrentVertexShaderHandle,
		 &mVertexShaderOverride);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews) ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::PSSetShaderResources>(Stage::PS, StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSSetShader(THIS_
	/* [annotation] */
	__in_opt ID3D11PixelShader *pPixelShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances) ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11PixelShader, &ID3D11DeviceContext::PSSetShader>
		(pPixelShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedPixelShaders,
		 G->hunting.mSelectedPixelShader,
		 &mCurrentPixelShader,
		 &mCurrentPixelShaderHandle,
		 &mPixelShaderOverride);

	if (pPixelShader) {
		// Set custom depth texture.
		if (mDevice->mZBufferResourceView)
		{
			LogDebug("  adding Z buffer to shader resources in slot 126.\n");

			_orig->PSSetShaderResources(126, 1, &mDevice->mZBufferResourceView);
			mTracker.RecordShaderResources(Stage::PS, 126, 1, &mDevice->mZBufferResourceView);
		}
	}
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSSetShader(THIS_
	/* [annotation] */
	__in_opt ID3D11GeometryShader *pShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances) ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11GeometryShader, &ID3D11DeviceContext::GSSetShader>
		(pShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedGeometryShaders,
		 G->hunting.mSelectedGeometryShader,
		 &mCurrentGeometryShader,
		 &mCurrentGeometryShaderHandle,
		 &mGeometryShaderOverride);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews) ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::GSSetShaderResources>(Stage::GS, StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews)  ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::HSSetShaderResources>(Stage::HS, StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSSetShader(THIS_
	/* [annotation] */
	__in_opt  ID3D11HullShader *pHullShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances)  ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11HullShader, &ID3D11DeviceContext::HSSetShader>
		(pHullShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedHullShaders,
		 G->hunting.mSelectedHullShader,
		 &mCurrentHullShader,
		 &mCurrentHullShaderHandle,
		 &mHullShaderOverride);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews)  ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::DSSetShaderResources>(Stage::DS, StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSSetShader(THIS_
	/* [annotation] */
	__in_opt  ID3D11DomainShader *pDomainShader,
	/* [annotation] */
	__in_ecount_opt(NumClassInstances)  ID3D11ClassInstance *const *ppClassInstances,
	UINT NumClassInstances)
{
	SetShader<ID3D11DomainShader, &ID3D11DeviceContext::DSSetShader>
		(pDomainShader, ppClassInstances, NumClassInstances,
		 &G->hunting.mVisitedDomainShaders,
		 G->hunting.mSelectedDomainShader,
		 &mCurrentDomainShader,
		 &mCurrentDomainShaderHandle,
		 &mDomainShaderOverride);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews)  ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::CSSetShaderResources>(Stage::CS, StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSSetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__in_ecount(NumViews) ID3D11ShaderResourceView *const *ppShaderResourceViews)
{
	SetShaderResources<&ID3D11DeviceContext::VSSetShaderResources>(Stage::VS, StartSlot, NumViews, ppShaderResourceViews);
}
