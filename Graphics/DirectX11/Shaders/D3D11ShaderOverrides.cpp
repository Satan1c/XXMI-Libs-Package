#include <d3d11_3.h>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Graphics/DirectX11/State/D3D11StateTracker.h"
#include <wrl/client.h>
#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include <optional>

void xxmi::d3d11::D3D11Context::ResolveShaderOverride(BoundShaderOverride *bound, const UINT64 hash)
{
	// Read before the lookup: if the map changes in between,
	// the next draw sees a newer generation and resolves again.
	bound->generation = G->shaders_d3d11.shader_override_generation;
	bound->override = nullptr;

	if (!G->shaders_d3d11.mShaderOverrideMap.empty()) {
		const ShaderOverrideMap::iterator i = lookup_shaderoverride(hash);
		if (i != G->shaders_d3d11.mShaderOverrideMap.end())
			bound->override = &i->second;
	}
}

ShaderOverride* xxmi::d3d11::D3D11Context::GetBoundShaderOverride(BoundShaderOverride &bound, const UINT64 hash)
{
	if (bound.generation != G->shaders_d3d11.shader_override_generation)
		ResolveShaderOverride(&bound, hash);

	return bound.override;
}

static bool shader_hash_needed()
{
	return !G->shaders_d3d11.mShaderOverrideMap.empty() || !shader_regex_groups.empty() || (G->hunting.hunting == HUNTING_MODE_ENABLED);
}

// Under mCriticalSection. A shader without a known hash leaves the current one unchanged.
static void update_current_shader_hash(ID3D11DeviceChild *shader, std::set<UINT64> *visitedShaders, UINT64 *currentShaderHash)
{
	const ShaderMap::iterator i = lookup_shader_hash(shader);
	if (i == G->shaders_d3d11.mShaders.end()) {
		LogDebug("  shader %p not found\n", shader);
		return;
	}

	*currentShaderHash = i->second;
	LogDebug("  shader found: handle = %p, hash = %016I64x\n", shader, *currentShaderHash);

	if ((G->hunting.hunting == HUNTING_MODE_ENABLED) && visitedShaders)
		visitedShaders->insert(*currentShaderHash);
}

// Under mCriticalSection. Returns the original shader if hunting asks for it, otherwise nullptr.
static ID3D11DeviceChild *lookup_original_for_hunting(ID3D11DeviceChild *shader, const UINT64 selectedShader, const UINT64 currentShaderHash)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return nullptr;

	if (G->hunting.fix_enabled && (G->hunting.marking_mode != MarkingMode::ORIGINAL || selectedShader != currentShaderHash))
		return nullptr;

	const ShaderReplacementMap::iterator i = lookup_original_shader(shader);

	return i == G->shaders_d3d11.mOriginalShaders.end() ? nullptr : i->second;
}

// Under mCriticalSection. Returns the shader live reloaded from ShaderFixes or patched by ShaderRegex, otherwise nullptr.
static ID3D11DeviceChild *lookup_reloaded_replacement(ID3D11DeviceChild *shader)
{
	const ShaderReloadMap::iterator i = lookup_reloaded_shader(shader);
	if (i == G->shaders_d3d11.mReloadedShaders.end() || i->second.replacement == nullptr)
		return nullptr;

	LogDebug("  shader replaced by: %p\n", i->second.replacement);

	// It might make sense to Release() the original shader, to recover memory on GPU -Bo3b
	//
	// No - we're already not incrementing the refcount since we don't bind it,
	// and if we released the original it would mean the game has an invalid pointer and can crash.
	// I wouldn't worry too much about GPU memory usage beyond leaks - the driver has a full virtual memory system and can swap rarely used resources out to system memory.
	// If we did want to do better here we could return a wrapper object when the game creates the original shader,
	// and manage original/replaced/reverted/etc from there.
	//   -DSS
	return i->second.replacement;
}

// Updates the current shader hash, and returns the shader to bind in place of the game's, or nullptr to bind the game's own.
// Other threads change the shader maps when they create or reload shaders or release a device,
// so the lookups share one lock and the result is referenced before it is left.
static Microsoft::WRL::ComPtr<ID3D11DeviceChild> find_replacement_shader(ID3D11DeviceChild *shader,
		std::set<UINT64> *visitedShaders, const UINT64 selectedShader, UINT64 *currentShaderHash)
{
	// Store as current shader. Need to do this even while not hunting for ShaderOverride section in BeforeDraw
	//
	// We also set the current shader hash, but as an optimization,
	// we skip the lookup if there are no ShaderOverride The lookup/find takes measurable amounts of CPU time.
	//
	// grumble grumble this optimisation caught me out *TWICE* grumble grumble -DSS
	const bool hash_needed = shader_hash_needed();

	// Not accurate, but if we have a bug where we reference this at least make sure we don't use the *wrong* hash
	if (!hash_needed)
		*currentShaderHash = 0;

	// Safe without the lock: a shader's own entry is added before the game gets its handle.
	if (!hash_needed && G->shaders_d3d11.mReloadedShaders.empty())
		return nullptr;

	CriticalSectionGuard(&G->locks.mCriticalSection);

	if (hash_needed)
		update_current_shader_hash(shader, visitedShaders, currentShaderHash);

	// Looked up even when the original is bound instead, so that the log names the replacement.
	ID3D11DeviceChild *replacement = lookup_reloaded_replacement(shader);
	ID3D11DeviceChild *original = lookup_original_for_hunting(shader, selectedShader, *currentShaderHash);

	return original ? original : replacement;
}

// The reference keeps the shader alive once the lock is left.
static Microsoft::WRL::ComPtr<ID3D11DeviceChild> find_original_shader(ID3D11DeviceChild *shader)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const ShaderReplacementMap::iterator i = lookup_original_shader(shader);

	return i == G->shaders_d3d11.mOriginalShaders.end() ? nullptr : i->second;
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
	Microsoft::WRL::ComPtr<ID3D11DeviceChild> replacement;

	// Always update the current shader handle no matter what so we can reliably check if a shader of a given type is bound and for certain types of old style filtering:
	*currentShaderHandle = pShader;

	if (pShader) {
		replacement = find_replacement_shader(pShader, visitedShaders, selectedShader, currentShaderHash);
		if (replacement)
			repl_shader = static_cast<ID3D11Shader*>(replacement.Get());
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
void xxmi::d3d11::D3D11Context::BindResources(const Stage stage)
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
	// Third generation of binding the stereo resources. We used to do this in the SetShader calls,
	// but that was problematic in certain games like Akiba's Trip that would unbind all resources between then and the following draw call.
	// We then did this in the draw/dispatch calls, which was very succesful,
	// but cost a few percent CPU time which can add up to a significant drop in framerate in CPU bound games.
	//
	// Our new strategy is to bind them when the context is created,
	// then make sure that they stay bound in the SetShaderResource() calls.
	// We do this after the SetD3D11Device call because we need mDevice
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

	// Only the immediate context is allowed to perform [Constants] initialisation,
	// as otherwise creating a deferred context could clobber any changes since then.
	// The only exception I can think of is if a deferred context is created before the immediate context,
	// but an immediate context will have to be created before the frame ends to execute that deferred context,
	// so the worst case is that a deferred context may run for one frame without the constants command list being run.
	// This situation is unlikely, and even if it does happen is unlikely to cause any issues in practice,
	// so let's not try to do anything heroic to deal with it.
	if (_orig->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
		LogInfo("BUG: InitIniParams called on a deferred context\n");
		DoubleBeepExit();
	}

	// The command list only changes ini params that are defined,
	// but for consistency we want all other ini params to be initialised as well:
	memset(G->config_d3d11.iniParams.data(), 0, sizeof(xxmi::core::Float4) * G->config_d3d11.iniParams.size());

	// Update the IniParams resource on the GPU before executing the [Constants] command list.
	// This ensures that it does get updated,
	// even if the [Constants] command list doesn't initialise any IniParam
	// (to non-zero), and we do this first in case [Constants] runs any custom shaders that may check IniParams.
	// This is a bit wasteful since in most cases we will update the resource twice in a row,
	// and the alternative is setting a flag to force update_params in the [Constants] command list,
	// but this is a cold path so a little extra overhead won't matter and I don't want to forget about this if further command list optimisations cause [Constants] to bail out early and not consider update_params at all.
	if (mDevice->mIniTexture) {
		hr = _orig->Map(mDevice->mIniTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
		if (SUCCEEDED(hr)) {
			memcpy(mappedResource.pData, G->config_d3d11.iniParams.data(), sizeof(xxmi::core::Float4) * G->config_d3d11.iniParams.size());
			_orig->Unmap(mDevice->mIniTexture, 0);
			Profiling::iniparams_updates++;
		} else {
			LogInfo("InitIniParams: Map failed\n");
		}
	}

	// The command list will take care of initialising any non-zero values:
	xxmi::PreSkips pre_skips;
	RunCommandList(mDevice, this, &G->runtime_d3d11.constants_command_list, nullptr, false,
		xxmi::GraphicsEventType::Standalone, &pre_skips);
	// We don't consider persistent globals set in the [Constants] pre command list as making the user config file dirty,
	// because this command list includes the user config file's [Constants] itself.
	G->config.user_config_dirty = false;
	RunCommandList(mDevice, this, &G->runtime_d3d11.post_constants_command_list, nullptr, true,
		xxmi::GraphicsEventType::Standalone, &pre_skips);

	// Only want to run [Constants] on initial load and config reload.
	// In some games we see additional DirectX devices & contexts being created (e.g.
	// this happens in DOAXVV when displaying any news) and we don't want to re-run Constants at that time,
	// since it may reset variables and resources back to default.
	//
	// This may also happen in some game's init paths if they create some throwaway devices (e.g.
	// to probe the system's capabilities) or potentially due to some overlays or other 3rd party tools.
	// In most of those cases running [Constants] once at launch still should be the preferred option,
	// so that variables don't get reset unexpectedly,
	// though it is conceivable that in some cases we might want to reinit custom resources,
	// shaders, discard caches and re-run [Constants] at that time.
	// That could simplify cases where we create a custom resource on one device and later need it on another
	// (which we now do through on-demand inter-device transfers - which has some limitations),
	// but I might wait until we have a proven need for that.
	G->runtime.constants_run = true;
}

// This function makes sure that the StereoParams and IniParams resources remain pinned whenever the game assigns shader resources:
template <void (__stdcall ID3D11DeviceContext::*OrigSetShaderResources)(THIS_
		UINT StartSlot,
		UINT NumViews,
		ID3D11ShaderResourceView *const *ppShaderResourceViews)>
void xxmi::d3d11::D3D11Context::SetShaderResources(const Stage stage, const UINT StartSlot, const UINT NumViews,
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

	if (G->resources.track_game_bindings)
		mGameBindings.SetShaderResources(stage, StartSlot, NumViews, ppShaderResourceViews);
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

ID3D11VertexShader* xxmi::d3d11::D3D11Context::SwitchVSShader(ID3D11VertexShader *shader)
{

	ID3D11VertexShader *pVertexShader;
	ID3D11ClassInstance *pClassInstances[256];
	UINT NumClassInstances = ARRAYSIZE(pClassInstances), i;

	// We can possibly save the need to get the current shader by saving the ClassInstances
	_orig->VSGetShader(&pVertexShader, pClassInstances, &NumClassInstances);
	_orig->VSSetShader(shader, pClassInstances, NumClassInstances);
	mTracker.RecordShader(Stage::VS, shader, NumClassInstances);

	for (i = 0; i < NumClassInstances; i++) {
		if (pClassInstances[i])
			pClassInstances[i]->Release();
	}

	return pVertexShader;
}

ID3D11PixelShader* xxmi::d3d11::D3D11Context::SwitchPSShader(ID3D11PixelShader *shader)
{

	ID3D11PixelShader *pPixelShader;
	ID3D11ClassInstance *pClassInstances[256];
	UINT NumClassInstances = ARRAYSIZE(pClassInstances), i;

	// We can possibly save the need to get the current shader by saving the ClassInstances
	_orig->PSGetShader(&pPixelShader, pClassInstances, &NumClassInstances);
	_orig->PSSetShader(shader, pClassInstances, NumClassInstances);
	mTracker.RecordShader(Stage::PS, shader, NumClassInstances);

	for (i = 0; i < NumClassInstances; i++) {
		if (pClassInstances[i])
			pClassInstances[i]->Release();
	}

	return pPixelShader;
}

#define ENABLE_LEGACY_FILTERS 1
void xxmi::d3d11::D3D11Context::ProcessShaderOverride(ShaderOverride *shaderOverride, const bool isPixelShader, DrawContext *data)
{
	bool use_orig = false;

	LogDebug("  override found for shader\n");

	// We really want to start deprecating all the old filters and switch to using the command list for much greater flexibility.
	// This if() will be optimised out by the compiler,
	// but is here to remind anyone looking at this that we don't want to extend this code further.
	if (ENABLE_LEGACY_FILTERS) {
		// Deprecated: The texture filtering support in the command list can match oD for the depth buffer,
		// which will return negative zero -0.0 if no depth buffer is assigned.
		if (shaderOverride->depth_filter != DepthBufferFilter::NONE) {
			const ID3D11DepthStencilView *pDepthStencilView = nullptr;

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
				const Microsoft::WRL::ComPtr<ID3D11DeviceChild> original = find_original_shader(mCurrentPixelShaderHandle);
				if (original && !data->marked_pink)
					data->oldPixelShader = SwitchPSShader(static_cast<ID3D11PixelShader*>(original.Get()));
			}
			else {
				const Microsoft::WRL::ComPtr<ID3D11DeviceChild> original = find_original_shader(mCurrentVertexShaderHandle);
				if (original)
					data->oldVertexShader = SwitchVSShader(static_cast<ID3D11VertexShader*>(original.Get()));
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

	// False when a reload removed every ShaderRegex section: the pass then only reverts the patch of an earlier one.
	bool has_regex_groups = false;

	// Hash of the patched bytecode, set once that is resolved.
	UINT64 patch_hash = 0;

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
static HRESULT create_stage_shader(ID3D11Device *device, const void *bytecode, const SIZE_T size,
		ID3D11ClassLinkage *linkage, ID3D11DeviceChild **shader)
{
	ID3D11Shader *created = nullptr;
	const HRESULT hr = (device->*CreateShader)(bytecode, size, linkage, &created);

	*shader = created;
	return hr;
}

static UINT64 current_regex_rules_serial()
{
	const std::shared_ptr<const ShaderRegexRules> rules = shader_regex_rules_snapshot();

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

	const auto status = orig_info->regex_job->Take(current_regex_rules_serial(), &result);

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
	const ShaderReloadMap::iterator orig_info_i = lookup_reloaded_shader(shader);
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
	snapshot->has_regex_groups = !shader_regex_groups.empty();

	return true;
}

// Phases (c) and (e), under mCriticalSection again:
// returns the shader's info only if nothing that phase (b) depended on has changed.
// A reload clears deferred_replacement_processed and bumps the generation,
// and can erase or recreate the map entry, so look it up afresh instead of keeping a pointer across the unlocked gap.
static OriginalShaderInfo *recheck_deferred_replacement(ID3D11DeviceChild *shader, const DeferredReplacementSnapshot &snapshot)
{
	const ShaderReloadMap::iterator orig_info_i = lookup_reloaded_shader(shader);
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
static bool prepare_deferred_analysis(OriginalShaderInfo *orig_info, const UINT64 hash, const wchar_t *shader_type)
{
	bool decompilation_required = false;

	// Detect shader model
	const auto it = G->shaders.mShaderModelCache.find(hash);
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
static bool analyse_deferred_shader(OriginalShaderInfo *orig_info, const UINT64 hash, const wchar_t *shader_type,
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
		for (const auto &parse_error : parse_errors)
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
		const UINT64 hash, const wchar_t *shader_type, std::shared_ptr<const ShaderRegexRules> rules)
{
	ShaderRegexJobInput input;
	const uint8_t *raw;

	if (!prepare_deferred_analysis(orig_info, hash, shader_type))
		return;

	raw = static_cast<const uint8_t *>(orig_info->byteCode->GetBufferPointer());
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
static bool apply_background_result(ShaderRegexJobResult *result, const UINT64 hash, const wchar_t *shader_type, wstring *tagline)
{
	if (!result->analysed)
		return false;

	tagline->append(result->tagline);

	// A patched result without bytecode has no blob to belong to, so its meta is not saved.
	const bool unpatchable = result->patched && result->bytecode.empty();
	if (!unpatchable)
		save_shader_regex_outcome(hash, shader_type, result->had_error, &result->match_ids, result->patched, &result->asm_text, tagline);

	if (!unpatchable && result->patched && result->cacheable)
		save_shader_regex_cache_bin(hash, shader_type, &result->bytecode);

	// The original shader stays bound unless a patch was created, and it still gets the groups' command lists, as in sync mode.
	// A failed creation was logged on the worker.
	if (!result->patched || unpatchable || !result->shader) {
		link_shader_regex_matches(result->match_ids, hash);
		return false;
	}

	return true;
}

// Turns the cache verdict into replacement bytecode, linking the matched groups now in sync mode, or at publish in async mode.
// Returns true when patched_bytecode holds a shader to create, or a background result holds a created one.
// A background result arrives as a miss, because the cache is not read for it.
static bool resolve_deferred_bytecode(OriginalShaderInfo *orig_info, ShaderRegexCacheHit *hit, DeferredReplacementSnapshot *snapshot,
		const UINT64 hash, const wchar_t *shader_type, wstring *tagline, vector<byte_t> *patched_bytecode)
{
	if (!snapshot->has_regex_groups)
		return false;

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
				shader_type, hash, static_cast<int>(hit->reason));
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

// A candidate has no ShaderFixes shader, so its replacement is either a ShaderRegex patch or the original shader:
// RevertMissingShaders and revert_regex_patch() leave the original in the slot, holding its own reference.
static bool has_regex_patch(const OriginalShaderInfo *orig_info, ID3D11DeviceChild *shader)
{
	if (!orig_info->deferred_replacement_candidate || !orig_info->replacement)
		return false;

	const ShaderReplacementMap::iterator original = lookup_original_shader(shader);

	return original == G->shaders_d3d11.mOriginalShaders.end()
		|| orig_info->replacement != original->second;
}

// Takes over the caller's reference on the new replacement.
static void swap_regex_patch(OriginalShaderInfo *orig_info, ID3D11DeviceChild *replacement, const wstring &tagline, const UINT64 patch_hash)
{
	if (orig_info->replacement)
		G->shaders_d3d11.retired_regex_patches.emplace_back().Attach(orig_info->replacement);

	orig_info->replacement = replacement;
	orig_info->infoText = tagline;
	orig_info->regex_patch_hash = patch_hash;
}

// Puts the original shader back when a patch from before a config reload has no successor.
// While a background analysis runs, the old patch stays until its result is known.
// Returns the shader to bind, or nullptr when there was nothing to revert.
static ID3D11DeviceChild *revert_regex_patch(OriginalShaderInfo *orig_info, ID3D11DeviceChild *shader)
{
	if (!orig_info || orig_info->regex_job || !has_regex_patch(orig_info, shader))
		return nullptr;

	const ShaderReplacementMap::iterator original = lookup_original_shader(shader);
	if (original == G->shaders_d3d11.mOriginalShaders.end()) {
		LogWarning("%S %016I64x has no original shader to go back to, keeping its ShaderRegex patch\n",
				orig_info->shaderType.c_str(), orig_info->hash);
		return nullptr;
	}

	LogInfo("%S %016I64x is no longer patched by ShaderRegex, reverting it\n", orig_info->shaderType.c_str(), orig_info->hash);

	original->second->AddRef();
	swap_regex_patch(orig_info, original->second, L"", 0);

	return original->second;
}

// A config reload clears the links but leaves the patches in place.
// When the new result is the same bytecode, this links the patch again and returns it, otherwise nullptr.
static ID3D11DeviceChild *keep_unchanged_patch(OriginalShaderInfo *orig_info, ID3D11DeviceChild *shader,
		const DeferredReplacementSnapshot &snapshot, const wstring &tagline, const UINT64 hash)
{
	if (!has_regex_patch(orig_info, shader) || orig_info->regex_patch_hash != snapshot.patch_hash)
		return nullptr;

	orig_info->infoText = tagline;
	link_shader_regex_matches(snapshot.deferred_links, hash);

	return orig_info->replacement;
}

// Phase (e), under mCriticalSection:
// installs the shader created without the lock, or releases it when the recheck fails.
// Returns the shader to bind, or nullptr when the result was dropped.
static ID3D11DeviceChild *publish_deferred_replacement(ID3D11DeviceChild *shader, const DeferredReplacementSnapshot &snapshot,
		ID3D11DeviceChild *created, const wstring &tagline, const UINT64 hash, const wchar_t *shader_type)
{
	OriginalShaderInfo *orig_info = recheck_deferred_replacement(shader, snapshot);

	if (!orig_info) {
		LogInfo("%S %016I64x shader was released or reloaded during replacement creation, dropping ours\n", shader_type, hash);
		created->Release();
		return nullptr;
	}

	// A shader reload loaded this one from ShaderFixes while we were unlocked:
	// keep it rather than overwrite it.
	// The map keeps owning that reference, as it does for ours below.
	if (!orig_info->deferred_replacement_candidate) {
		created->Release();
		return orig_info->replacement;
	}

	// Update replacement map so we don't have to repeat this process.
	// Not updating the bytecode in the replaced shader map:
	// we do that elsewhere, but I think that is a bug.
	// Need to untangle that first.
	swap_regex_patch(orig_info, created, tagline, snapshot.patch_hash);

	link_shader_regex_matches(snapshot.deferred_links, hash);

	return created;
}

// Binds the shader that took the place of the current one in time for this draw call:
// VSBUGWORKAROUND: VS2013 toolchain has a bug that mistakes a member pointer called "SetShader" for the SetShader we have in D3D11Context,
// even though the member pointer we were passed very clearly points to a member function of ID3D11DeviceContext.
// VS2015 toolchain does not suffer from this bug.
template <class ID3D11Shader,
	void (__stdcall ID3D11DeviceContext::*GetShaderVS2013BUGWORKAROUND)(ID3D11Shader**, ID3D11ClassInstance**, UINT*),
	void (__stdcall ID3D11DeviceContext::*SetShaderVS2013BUGWORKAROUND)(ID3D11Shader*, ID3D11ClassInstance*const*, UINT)
>
void xxmi::d3d11::D3D11Context::BindDeferredReplacement(ID3D11DeviceChild *replacement)
{
	ID3D11Shader *orig_shader = nullptr, *new_shader = static_cast<ID3D11Shader*>(replacement);
	ID3D11ClassInstance *class_instances[256];
	UINT num_instances = ARRAYSIZE(class_instances);
	unsigned i;

	if (!new_shader)
		return;

	(_orig->*GetShaderVS2013BUGWORKAROUND)(&orig_shader, class_instances, &num_instances);
	(_orig->*SetShaderVS2013BUGWORKAROUND)(new_shader, class_instances, num_instances);
	mTracker.RecordShader(ShaderStage<ID3D11Shader>(), new_shader, num_instances);

	if (orig_shader)
		orig_shader->Release();

	for (i = 0; i < num_instances; i++) {
		if (class_instances[i])
			class_instances[i]->Release();
	}
}

// This function will run the ShaderRegex engine to automatically patch shaders on the fly and/or insert command lists on the fly.
// This may seem like a slightly unusual place to run this,
// but the reason is because of another upcoming feature that may decide to patch shaders at the last possible moment once the pipeline state is known,
// and this is the best point to do that. Later we can look into running the ShaderRegex engine earlier
// (at least on initial load when not hunting),
// but for now to keep things simpler we will do all the auto patching from one place.
//
// We do want to avoid replacing a shader that has already been replaced from ShaderFixes,
// either at shader creation time, or dynamically by the mReloadedShaders map - user replaced shaders should always take priority over automatically replaced shaders.
template <class ID3D11Shader,
	void (__stdcall ID3D11DeviceContext::*GetShaderVS2013BUGWORKAROUND)(ID3D11Shader**, ID3D11ClassInstance**, UINT*),
	void (__stdcall ID3D11DeviceContext::*SetShaderVS2013BUGWORKAROUND)(ID3D11Shader*, ID3D11ClassInstance*const*, UINT),
	HRESULT (__stdcall ID3D11Device::*CreateShader)(const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11Shader**)
>
void xxmi::d3d11::D3D11Context::DeferredShaderReplacement(ID3D11DeviceChild *shader, const UINT64 hash, const wchar_t *shader_type)
{
	const auto bind_replacement = [this](ID3D11DeviceChild *new_shader) {
		BindDeferredReplacement<ID3D11Shader, GetShaderVS2013BUGWORKAROUND, SetShaderVS2013BUGWORKAROUND>(new_shader);
	};

	ID3D11Shader *patched_shader = nullptr;
	// Assigned under the lock, so another thread cannot free the shader before it is bound:
	Microsoft::WRL::ComPtr<ID3D11DeviceChild> replacement;
	ID3D11ClassLinkage *linkage = nullptr;
	OriginalShaderInfo *orig_info = nullptr;
	HRESULT hr;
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

	// Phase (b), without the global lock:
	// the store has its own mutex and reads only the snapshot, never G.
	ShaderRegexCacheHit hit;
	if (!snapshot.background_result && snapshot.has_regex_groups)
		hit = read_shader_regex_cache(snapshot.cache_config, hash, shader_type);

	// Phase (c)
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	orig_info = recheck_deferred_replacement(shader, snapshot);
	if (!orig_info || !resolve_deferred_bytecode(orig_info, &hit, &snapshot, hash, shader_type, &tagline, &patched_bytecode)) {
		replacement = revert_regex_patch(orig_info, shader);
		LeaveCriticalSection(&G->locks.mCriticalSection);

		bind_replacement(replacement.Get());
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

	const vector<byte_t> &new_bytecode = snapshot.background_result ? snapshot.background_result->bytecode : patched_bytecode;
	snapshot.patch_hash = fnv_64_buf(new_bytecode.data(), new_bytecode.size());

	replacement = keep_unchanged_patch(orig_info, shader, snapshot, tagline, hash);
	if (replacement) {
		LeaveCriticalSection(&G->locks.mCriticalSection);

		bind_replacement(replacement.Get());
		return;
	}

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

			EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			replacement = revert_regex_patch(recheck_deferred_replacement(shader, snapshot), shader);
			LeaveCriticalSection(&G->locks.mCriticalSection);

			bind_replacement(replacement.Get());
			return;
		}
	}

	// Phase (e)
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	CleanupShaderMaps(patched_shader);
	replacement = publish_deferred_replacement(shader, snapshot, patched_shader, tagline, hash, shader_type);

	// Now that we've finished updating our data structures we can drop the critical section before calling into DirectX to bind the replacement shader.
	// This was necessary to avoid a deadlock with the resource release tracker,
	// but that now uses a different lock.
	LeaveCriticalSection(&G->locks.mCriticalSection);

	bind_replacement(replacement.Get());
}

static bool deferred_replacement_needed()
{
	return !shader_regex_groups.empty() || G->shaders_d3d11.may_have_regex_patches;
}

void xxmi::d3d11::D3D11Context::DeferredShaderReplacementBeforeDraw()
{
	Profiling::State profiling_state;

	if (!deferred_replacement_needed())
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
	if (!deferred_replacement_needed())
		return;

	if (!mCurrentComputeShaderHandle)
		return;

	DeferredShaderReplacement<ID3D11ComputeShader,
		&ID3D11DeviceContext::CSGetShader,
		&ID3D11DeviceContext::CSSetShader,
		&ID3D11Device::CreateComputeShader>
		(mCurrentComputeShaderHandle, mCurrentComputeShader, L"cs");
}
