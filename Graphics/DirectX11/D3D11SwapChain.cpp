// Include before util.h (or any header that includes util.h) to get pretty
// version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/D3D11SwapChain.h"
#include "Graphics/DirectX11/D3D11Device.h"

#include "Core/Logging/log.h"
#include "Graphics/DirectX11/util.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Platform/Windows/Sound/SoundEngine.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Platform/Windows/Os/ReShadeRuntime.hpp"
#include "dll_log.hpp"
#include "com_ptr.hpp"
#include "com_utils.hpp"


// Needs to be set whenever a DXGI call can end up in 'CDXGISwapChain::EnsureChildDeviceInternal', to avoid hooking internal D3D device creation
extern thread_local bool g_in_dxgi_runtime;

// -----------------------------------------------------------------------------
// SetWindowPos hook, activated by full_screen=2 in d3dx.ini
static decltype(&::SetWindowPos) fnOrigSetWindowPos = nullptr;

static BOOL WINAPI Hooked_SetWindowPos(
	_In_ HWND hWnd,
	_In_opt_ HWND hWndInsertAfter,
	_In_ int X,
	_In_ int Y,
	_In_ int cx,
	_In_ int cy,
	_In_ UINT uFlags)
{
	if (G->config.SCREEN_FULLSCREEN == 2) {
		// Do nothing - passing this call through could change the game
		// to a borderless window. Needed for The Witness.
		return true;
	}

	return fnOrigSetWindowPos(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
}

void InstallSetWindowPosHook()
{
	// Only attempt to hook it once:
	if (fnOrigSetWindowPos != nullptr)
		return;

	HMODULE user32 = GetModuleHandleW(L"user32.dll");

	bool success = QueueHook(user32, "SetWindowPos", Hooked_SetWindowPos, &fnOrigSetWindowPos);

	if (success)
		success = InstallQueuedHooks();

	if (!success)
	{
		LogOverlay(LOG_DIRE, "Failed to hook SetWindowPos for full_screen=2\n");
		return;
	}

	LogInfo("Successfully hooked SetWindowPos for full_screen=2\n");
}

// -----------------------------------------------------------------------------

// In the Elite Dangerous case, they Release the D3D11 context objects before creating the swap chain.
// That causes problems, because we are not expecting anyone to get here without having a valid context.
// They later call GetImmediateContext, which will generate a wrapped context.  So,
// since we need the context for our Overlay, let's do that a litte early in this case,
// which will save the reference for their GetImmediateContext call.

xxmi::d3d11::D3D11SwapChain::D3D11SwapChain(IDXGIFactory *pFactory, IDXGISwapChain1 *pSwapChain, xxmi::d3d11::D3D11Device *pDevice, xxmi::d3d11::D3D11Context *pContext)
{
	_interface_version = 1;

	_orig = pSwapChain;

	mFactory = pFactory;
	mDevice = pDevice;
	mContext = pContext;

	// Keep the factory, device and context alive while the swap chain exists.
	mFactory->AddRef();
	mDevice->AddRef();
	if (mContext) {
		mContext->AddRef();
	} else {
		ID3D11DeviceContext *tmpContext = nullptr;

		// GetImmediateContext ensures the immediate D3D11 context exists.
		mDevice->GetImmediateContext(&tmpContext);
		mContext = mDevice->GetD3D11Context();
	}

	mDevice->SetSwapChain(this);

	try {
		// Create Overlay class that will be responsible for drawing any text
		// info over the game. Using the D3D11 device and context we gave the game.
		mOverlay = new Overlay(mDevice, mContext, _orig);
	}
	catch (...) {
		LogInfo("  *** Failed to create Overlay. Exception caught.\n");
		mOverlay = nullptr;
	}

	COM_LOG_INFO("[D3D11SwapChain][CREATE]: this=%p@%p device=%p context=%p",
		this, _orig, mDevice, mContext);
}

xxmi::d3d11::D3D11SwapChain::D3D11SwapChain(IDXGIFactory* factory, IDXGISwapChain* pSwapChain, xxmi::d3d11::D3D11Device* pDevice, xxmi::d3d11::D3D11Context* pContext) :
	D3D11SwapChain(factory, static_cast<IDXGISwapChain1*>(pSwapChain), pDevice, pContext)
{
	_interface_version = 0;
}

xxmi::d3d11::D3D11SwapChain::~D3D11SwapChain()
{
	if (last_fullscreen_swap_chain == _orig)
		last_fullscreen_swap_chain = nullptr;

	if (mOverlay)
		delete mOverlay;

	ReleaseGameBackBufferBindings();

	if (mDevice) {
		if (mDevice->GetSwapChain() == this) {
			COM_LOG_DEBUG("[D3D11SwapChain][DETACH]: device=%p (this=%p@%p)", mDevice, this, _orig);
			mDevice->SetSwapChain(nullptr);
		}
		mDevice->Release();
	}

	if (mContext)
		mContext->Release();

	if (mFactory)
		mFactory->Release();
}

// D3D11 unbinds a back buffer's view when the buffer becomes a render target, but the game bindings still hold it,
// and one reference left on a back buffer makes ResizeBuffers fail.
void xxmi::d3d11::D3D11SwapChain::ReleaseGameBackBufferBindings()
{
	if (!mContext || !G->resources.track_game_bindings)
		return;

	DXGI_SWAP_CHAIN_DESC desc;
	const HRESULT hr = _orig->GetDesc(&desc);
	if (FAILED(hr)) {
		LogInfo("  Game bindings of the back buffers not released: GetDesc failed, result = %x\n", hr);
		return;
	}

	for (UINT i = 0; i < desc.BufferCount; i++) {
		com_ptr<ID3D11Resource> back_buffer;

		// A swap chain that discards its buffers only gives out the first.
		if (FAILED(_orig->GetBuffer(i, IID_PPV_ARGS(&back_buffer))))
			return;

		mContext->mGameBindings.ReleaseViewsOf(back_buffer.get());
	}
}

bool xxmi::d3d11::D3D11SwapChain::check_and_upgrade_interface(REFIID riid)
{
	if (riid == __uuidof(this) ||
		riid == __uuidof(IUnknown) ||
		riid == __uuidof(IDXGIObject) ||
		riid == __uuidof(IDXGIDeviceSubObject))
		return true;

	static constexpr IID iid_lookup[] = {
		__uuidof(IDXGISwapChain),
		__uuidof(IDXGISwapChain1),
		__uuidof(IDXGISwapChain2),
		__uuidof(IDXGISwapChain3),
		__uuidof(IDXGISwapChain4),
	};

	for (unsigned short version = 0; version < std::size(iid_lookup); ++version)
	{
		if (riid != iid_lookup[version])
			continue;

		if (version > _interface_version)
		{
			IUnknown* new_interface = nullptr;
			if (FAILED(_orig->QueryInterface(riid, reinterpret_cast<void**>(&new_interface))))
				return false;
//#if RESHADE_VERBOSE_LOG
//			reshade::log::message(reshade::log::level::debug, "Upgrading IDXGISwapChain%hu object %p to IDXGISwapChain%hu.", _interface_version, this, version);
//#endif
			const IDXGISwapChain1* const previous = _orig;
			const unsigned short previous_version = _interface_version;

			_orig->Release();
			_orig = static_cast<IDXGISwapChain1*>(new_interface);
			_interface_version = version;

			COM_LOG_INFO("[D3D11SwapChain][INTERFACE_UPGRADE]: IDXGISwapChain%hu -> IDXGISwapChain%hu (wrapper=%p original_before=%p original_after=%p)",
				static_cast<unsigned int>(previous_version), static_cast<unsigned int>(_interface_version), this, previous, _orig);
		}

		return true;
	}

	return false;
}

IDXGISwapChain1* xxmi::d3d11::D3D11SwapChain::GetOrigSwapChain1()
{
	LogDebug("D3D11SwapChain::GetOrigSwapChain returns %p\n", _orig);
	return _orig;
}

void xxmi::d3d11::D3D11SwapChain::DrawOverlay()
{
	if (mOverlay && !G->hunting.suppress_overlay)
		mOverlay->DrawOverlay();
	G->hunting.suppress_overlay = false;
}

// Called at each DXGI::Present() to give us reliable time to execute user
// input and hunting commands.

void xxmi::d3d11::D3D11SwapChain::RunFrameActions()
{
	LogDebug("Running frame actions.  Device: %p\n", mDevice);

	// Regardless of log settings, since this runs every frame, let's flush the log
	// so that the most lost will be one frame worth.  Tradeoff of performance to accuracy
	if (LogFile) fflush(LogFile);

	// New records are written every time a shader is first analysed,
	// so the ShaderRegex cache metadata is written here once per frame instead of once per shader.
	// The dirty check runs before the cache mutex is taken, so a frame with nothing to write does no work:
	if (!shader_regex_cache_flush())
		LogWarning("ShaderRegexCache: per-frame flush FAILED\n");

	const uint64_t system_tick_count = GetSystemTicks();

	G->timing.gFrameTime = (system_tick_count - G->timing.gSystemTickCount) / 1'000'000.0f;
	G->timing.gTime = (system_tick_count - G->timing.ticks_at_launch) / 1'000'000.0f;

	G->timing.gSystemTickCount = system_tick_count;

	G->timing.gFPSCounter.Update(system_tick_count);

	// Run the command list here, before drawing the overlay so that a
	// custom shader on the present call won't remove the overlay. Also,
	// run this before most frame actions so that this can be considered as
	// a pre-present command list. We have a separate post-present command
	// list after the present call in case we need to restore state or
	// affect something at the start of the frame.
	RetryPendingConstants(mDevice, mContext);
	present_pre_skips.clear();
	RunCommandList(mDevice, mContext, &G->runtime_d3d11.present_command_list, nullptr, false, xxmi::GraphicsEventType::Present, &present_pre_skips);

	if (G->analysis.analyse_frame) {
		// We don't allow hold to be changed mid-frame due to potential
		// for filename conflicts, so use def_analyse_options:
		if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD) {
			// If using analyse_options=hold we don't stop the
			// analysis at the frame boundary (it will be stopped
			// at the key up event instead), but we do increment
			// the frame count and reset the draw count:
			G->analysis.analyse_frame_no++;
		} else {
			G->analysis.analyse_frame = false;
			if (G->shaders.DumpUsage)
				DumpUsage(G->analysis.ANALYSIS_PATH);
			LogOverlayW(LOG_INFO, L"Frame analysis saved to %ls\n", G->analysis.ANALYSIS_PATH);
		}
	}

	// NOTE: Now that key overrides can check an ini param, the ordering of
	// this and the present_command_list is significant. We might set an
	// ini param during a frame for scene detection, which is checked on
	// override activation, then cleared from the command list run on
	// present. If we ever needed to run the command list before this
	// point, we should consider making an explicit "pre" command list for
	// that purpose rather than breaking the existing behaviour.
	const bool newEvent = DispatchInputEvents(mDevice);

	// Retires finished one-shots and picks up an audio device change.
	// Does nothing at all until an ini has asked for a sound:
	SoundEngine::sound_engine_update();

	{
		const xxmi::d3d11::DispatchDeviceScope device_scope(mDevice);

		OverrideTransition::UpdatePresets();
		CurrentTransition.UpdateTransitions();
	}

	// The config file is not safe to reload from within the input handler
	// since it needs to change the key bindings, so it sets this flag
	// instead and we handle it now.
	// The reload replaces both present lists and their gates, so the skips noted so far belong to the old ones.
	// The new post list runs once without its pre list.
	const auto reload_config = [this] {
		ReloadConfig(mDevice);
		present_pre_skips.clear();
	};

	if (G->config.gReloadConfigPending)
		reload_config();

	// Regular LoadConfigFile() on startup fails to properly load all resources in some edge cases 
	// So, as bandaid solution, it has some sense to force ReloadConfig() after DLL is fully initialized
	// This way resources will be loaded properly before modded object appear on screen and cause crash
	if (G->config.gConfigInitialized) {
		// Autosave persistent variables every gSettingsAutoSaveInterval seconds
		if (G->timing.gTime - G->config.gSettingsSaveTime > G->config.gSettingsAutoSaveInterval) {
			if (SavePersistentSettings())
				SaveUnknownPersistentSettings();
			//LogOverlay(LOG_INFO, "Saved Persistent Variables\n");
		}
	}
	else {
		if (G->timing.gTime > G->config.gConfigInitializationDelay) {
			G->config.gConfigInitialized = true;
			reload_config();
		}
	}

	// Draw the on-screen overlay text with hunting and informational
	// messages, before final Present. We now do this after the shader and
	// config reloads, so if they have any notices we will see them this
	// frame (just in case we crash next frame or something).
	DrawOverlay();

	// This must happen on the same side of the config and shader reloads
	// to ensure the config reload can't clear messages from the shader
	// reload. It doesn't really matter which side we do it on at the
	// moment, but let's do it last, because logically it makes sense to be
	// incremented when we call the original present call:
	G->timing.frame_no++;
	mContext->ResetCallCounters();
	Profiling::async_applies += G->async_apply_budget.applied();
	Profiling::async_deferred += G->async_apply_budget.deferred();
	G->async_apply_budget.reset_frame();

	// When not hunting most keybindings won't have been registered, but
	// still skip the below logic that only applies while hunting.
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	// Update the huntTime whenever we get fresh user input.
	if (newEvent)
		G->hunting.huntTime = time(nullptr);

	// Clear buffers after some user idle time.  This allows the buffers to be
	// stable during a hunt, and cleared after one minute of idle time.  The idea
	// is to make the arrays of shaders stable so that hunting up and down the arrays
	// is consistent, while the user is engaged.  After 1 minute, they are likely onto
	// some other spot, and we should start with a fresh set, to keep the arrays and
	// active shader list small for easier hunting.  Until the first keypress, the arrays
	// are cleared at each thread wake, just like before. 
	// The arrays will be continually filled by the SetShader sections, but should 
	// rapidly converge upon all active shaders.

	if (difftime(time(nullptr), G->hunting.huntTime) > 60) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		TimeoutHuntingBuffers();
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
}

#pragma region IUnknown

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::QueryInterface(REFIID riid, void ** ppvObj)
{
	if (!ppvObj)
	{
		LogDebug("[D3D11SwapChain]: QueryInterface(%s) -> NULL_OUTPUT_POINTER (hr=0x%08X via=error this=%p@%p)\n",
			NameFromIID(riid).c_str(), static_cast<unsigned int>(E_POINTER), this, _orig);
		return E_POINTER;
	}

	*ppvObj = nullptr;

	if (check_and_upgrade_interface(riid))
	{
		AddRef();
		*ppvObj = this;
		LogDebug("[D3D11SwapChain]: QueryInterface(%s) -> %p (hr=0x%08X via=wrapper this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// Interface ID to query the original object from a proxy object
	if (riid == IID_UnwrappedObject)
	{
		_orig->AddRef();
		*ppvObj = _orig;
		LogDebug("[D3D11SwapChain]: QueryInterface(%s) -> %p (hr=0x%08X via=unwrapped_original this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// Everything else goes to the real object
	const HRESULT hr = _orig->QueryInterface(riid, ppvObj);
	LogDebug("[D3D11SwapChain]: QueryInterface(%s) -> %p (hr=0x%08X via=original this=%p@%p)\n",
		NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(hr), this, _orig);

	return hr;
}

ULONG STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::AddRef()
{
	const ULONG ref_orig = _orig->AddRef();
	const ULONG ref = InterlockedIncrement(&_ref);
	//LogDebug("[D3D11SwapChain][ADDREF] wrapper=%p original=%p ref=%lu ref_orig=%lu\n", this, _orig, ref, ref_orig);
	return ref;
}

ULONG STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::Release()
{
	const void* const wrapper = this;
	const auto orig = _orig;

	const ULONG ref = InterlockedDecrement(&_ref);

	if (ref != 0)
	{
		const ULONG ref_orig = _orig->Release();
		//LogDebug("[D3D11SwapChain]: Release(%p) -> ref=%lu orig_ref=%lu (this=%p@%p)\n", wrapper, ref, ref_orig, wrapper, orig);
		return ref;
	}
	
	delete this;

	const ULONG ref_orig = orig->Release();

	COM_LOG_INFO("[D3D11SwapChain][DESTROY]: ref=0 orig_ref=%lu (this=%p@%p)", ref_orig, wrapper, orig);

	return 0;
}

#pragma endregion IUnknown

#pragma region IDXGIObject

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetPrivateData(REFGUID Name, const UINT DataSize, const void* pData)
{
	LogInfo("D3D11SwapChain::SetPrivateData(%s@%p) called with GUID: %s\n", type_name(this), this, NameFromIID(Name).c_str());
	LogInfo("  DataSize = %d\n", DataSize);

	const HRESULT hr = _orig->SetPrivateData(Name, DataSize, pData);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetPrivateDataInterface(REFGUID Name, const IUnknown* pUnknown)
{
	LogInfo("D3D11SwapChain::SetPrivateDataInterface(%s@%p) called with GUID: %s\n", type_name(this), this, NameFromIID(Name).c_str());

	const HRESULT hr = _orig->SetPrivateDataInterface(Name, pUnknown);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetPrivateData(REFGUID Name, UINT* pDataSize, void* pData)
{
	LogInfo("D3D11SwapChain::GetPrivateData(%s@%p) called with GUID: %s\n", type_name(this), this, NameFromIID(Name).c_str());

	const HRESULT hr = _orig->GetPrivateData(Name, pDataSize, pData);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetParent(REFIID riid, void** ppParent)
{
	LogInfo("D3D11SwapChain::GetParent(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(riid).c_str());

	if (!ppParent)
		return E_POINTER;

	*ppParent = nullptr;

	const HRESULT hr = mFactory->QueryInterface(riid, ppParent);
	if (FAILED(hr))
	{
		LogInfo("  failed result = %x for %p\n", hr, ppParent);
		return hr;
	}

	LogInfo("  returns result = %#x, handle = %p\n", hr, SUCCEEDED(hr) ? *ppParent : nullptr);
	return hr;
}

#pragma endregion IDXGIObject

#pragma region IDXGIDeviceSubObject

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetDevice(REFIID riid, void** ppDevice)
{
	LogDebug("D3D11SwapChain::GetDevice(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(riid).c_str());

	if (!ppDevice)
		return E_POINTER;

	*ppDevice = nullptr;

	const HRESULT hr = mDevice->QueryInterface(riid, ppDevice);

	LogDebug("  returns result = %x, handle = %p\n", hr, SUCCEEDED(hr) ? *ppDevice : nullptr);
	return hr;
}

#pragma endregion IDXGIDeviceSubObject

#pragma region IDXGISwapChain

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::Present(const UINT SyncInterval, const UINT Flags)
{
	LogDebug("D3D11SwapChain::Present(%s@%p) called with\n", type_name(this), this);
	LogDebug("  SyncInterval = %d\n", SyncInterval);
	LogDebug("  Flags = %d\n", Flags);

	on_present(Flags);

	assert(!g_in_dxgi_runtime);
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->Present(SyncInterval, Flags);
	g_in_dxgi_runtime = false;
	mContext->mTracker.MarkAllUnknown();

	on_finish_present(hr, Flags);

	LogDebug("  returns %x\n", hr);
	return hr;
}

// Keeps the selected buffer positions inside the visited lists, which change every frame.
static void update_hunting_selection(const xxmi::d3d11::D3D11Device *device)
{
	if (G->hunting.overlay_buffer_hash_lifetime >= 0)
		PurgeStaleVisitedBufferHashes(device);

	if (G->hunting.mSelectedIndexBufferPos == INT_MAX) {
		G->hunting.mSelectedIndexBufferPos = static_cast<int>(G->hunting.mVisitedIndexBuffers.size()) - 1;
		G->hunting.mSelectedIndexBuffer = *std::prev(G->hunting.mVisitedIndexBuffers.end());
	}

	if (G->hunting.mSelectedVertexBufferPos == INT_MAX) {
		G->hunting.mSelectedVertexBufferPos = static_cast<int>(G->hunting.mVisitedVertexBuffers.size()) - 1;
		G->hunting.mSelectedVertexBuffer = *std::prev(G->hunting.mVisitedVertexBuffers.end());
	}

	if (!G->hunting.gResetSelectedVertexBufferSlotId || G->hunting.mVisitedVertexBuffers.empty())
		return;

	G->hunting.mSelectedVertexBuffer = *G->hunting.mVisitedVertexBuffers.begin();
	G->hunting.mSelectedVertexBufferPos = 0;
	G->hunting.gResetSelectedVertexBufferSlotId = false;
}

void xxmi::d3d11::D3D11SwapChain::on_present(const UINT flags, [[maybe_unused]] const DXGI_PRESENT_PARAMETERS* params)
{
	Profiling::State profiling_state = {0};

	if (!(flags & DXGI_PRESENT_TEST)) {
		// Profiling::mode may change below, so make a copy
		const bool profiling = Profiling::mode == Profiling::Mode::SUMMARY;

		if (profiling)
			Profiling::start(&profiling_state);

		if (G->hunting.hunting == HUNTING_MODE_ENABLED)
			update_hunting_selection(mDevice);

		if (G->resources.track_region_hashes) {
			CriticalSectionGuard(&G->locks.mCriticalSection);
			ClearRegionHashesGlobalCache();
		}

		// Every presented frame, we want to take some CPU time to run our actions,
		// which enables hunting, and snapshots, and aiming overrides and other inputs
		RunFrameActions();

		if (profiling)
			Profiling::end(&profiling_state, &Profiling::present_overhead);
	}
}

void xxmi::d3d11::D3D11SwapChain::on_finish_present(const HRESULT hr, const UINT flags)
{
	Profiling::State profiling_state = { 0 };

	if (!(flags & DXGI_PRESENT_TEST)) {
		const bool profiling = Profiling::mode == Profiling::Mode::SUMMARY;
		if (profiling)
			Profiling::start(&profiling_state);

		// Run the post present command list now, which can be used to restore
		// state changed in the pre-present command list, or to perform some
		// action at the start of a frame:
		RunCommandList(mDevice, mContext, &G->runtime_d3d11.post_present_command_list, nullptr, true, xxmi::GraphicsEventType::Present, &present_pre_skips);

		if (profiling)
			Profiling::end(&profiling_state, &Profiling::present_overhead);
	}
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetBuffer(const UINT Buffer, REFIID riid, void** ppSurface)
{
	LogDebug("D3D11SwapChain::GetBuffer(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(riid).c_str());

	const HRESULT hr = _orig->GetBuffer(Buffer, riid, ppSurface);
	LogDebug("  returns %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetFullscreenState(BOOL Fullscreen, IDXGIOutput* pTarget)
{
	LogInfo("D3D11SwapChain::SetFullscreenState(%s@%p) called with\n", type_name(this), this);
	LogInfo("  Fullscreen = %d\n", Fullscreen);
	LogInfo("  Target = %p\n", pTarget);

	if (G->config.SCREEN_FULLSCREEN > 0)
	{
		if (G->config.SCREEN_FULLSCREEN == 2) {
			// We install this hook on demand to avoid any possible
			// issues with hooking the call when we don't need it.
			// Unconfirmed, but possibly related to:
			// https://forums.geforce.com/default/topic/685657/3d-vision/3dmigoto-now-open-source-/post/4801159/#4801159
			InstallSetWindowPosHook();
		}

		Fullscreen = true;
		LogInfo("->Fullscreen forced = %d\n", Fullscreen);
	}

	//if (pTarget)	
	//	hr = _orig->SetFullscreenState(Fullscreen, pTarget->m_pOutput);
	//else
	//	hr = _orig->SetFullscreenState(Fullscreen, 0);

	if (Fullscreen)
		last_fullscreen_swap_chain = _orig;

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->SetFullscreenState(Fullscreen, pTarget);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	LogInfo("  returns %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetFullscreenState(BOOL* pFullscreen, IDXGIOutput** ppTarget)
{
	LogDebug("D3D11SwapChain::GetFullscreenState(%s@%p) called\n", type_name(this), this);

	//IDXGIOutput *origOutput;
	//HRESULT hr = _orig->GetFullscreenState(pFullscreen, &origOutput);
	//if (hr == S_OK)
	//{
	//	*ppTarget = IDXGIOutput::GetDirectOutput(origOutput);
	//	if (pFullscreen) LogInfo("  returns Fullscreen = %d\n", *pFullscreen);
	//	if (ppTarget) LogInfo("  returns target IDXGIOutput = %x, wrapper = %x\n", origOutput, *ppTarget);
	//}

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->GetFullscreenState(pFullscreen, ppTarget);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	LogDebug("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetDesc(DXGI_SWAP_CHAIN_DESC* pDesc)
{
	LogDebug("D3D11SwapChain::GetDesc(%s@%p) called\n", type_name(this), this);

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->GetDesc(pDesc);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	if (hr == S_OK)
	{
		if (pDesc) LogDebug("  returns Windowed = %d\n", pDesc->Windowed);
		if (pDesc) LogDebug("  returns Width = %d\n", pDesc->BufferDesc.Width);
		if (pDesc) LogDebug("  returns Height = %d\n", pDesc->BufferDesc.Height);
		if (pDesc) LogDebug("  returns Refresh rate = %f\n",
			static_cast<float>(pDesc->BufferDesc.RefreshRate.Numerator) / static_cast<float>(pDesc->BufferDesc.RefreshRate.Denominator));
	}

	LogDebug("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::ResizeBuffers(const UINT BufferCount, const UINT Width, const UINT Height, const DXGI_FORMAT NewFormat, const UINT SwapChainFlags)
{
	LogInfo("D3D11SwapChain::ResizeBuffers(%s@%p) called\n", type_name(this), this);

	if (G->runtime.mResolutionInfo.from == GetResolutionFrom::SWAP_CHAIN)
	{
		G->runtime.mResolutionInfo.width = Width;
		G->runtime.mResolutionInfo.height = Height;
		LogInfo("  Got resolution from swap chain: %ix%i\n",
			G->runtime.mResolutionInfo.width, G->runtime.mResolutionInfo.height);
	}

	ReleaseGameBackBufferBindings();

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->ResizeBuffers(BufferCount, Width, Height, NewFormat, SwapChainFlags);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::ResizeTarget(const DXGI_MODE_DESC* pNewTargetParameters)
{
	DXGI_MODE_DESC new_desc;

	LogInfo("D3D11SwapChain::ResizeTarget(%s@%p) called\n", type_name(this), this);
	LogInfo("  Width: %d, Height: %d\n", pNewTargetParameters->Width, pNewTargetParameters->Height);
	LogInfo("     Refresh rate = %f\n",
		static_cast<float>(pNewTargetParameters->RefreshRate.Numerator) / static_cast<float>(pNewTargetParameters->RefreshRate.Denominator));

	// Historically we have only forced the refresh rate when full-screen.
	// I don't know if we ever had a good reason for that, but it
	// complicates forcing the refresh rate in games that start windowed
	// and later switch to full screen, depending on the order in which
	// the game calls ResizeTarget and SetFullscreenState so now forcing it
	// unconditionally to see how that goes. Helps Unity games work with 3D
	// TV play. If we need to restore the old behaviour for some reason,
	// check the git history, but we will need further heroics.
	//
	// UE4 does SetFullscreenState -> ResizeBuffers -> ResizeTarget
	// Unity does ResizeTarget -> SetFullscreenState -> ResizeBuffers

	memcpy(&new_desc, pNewTargetParameters, sizeof(DXGI_MODE_DESC));
	ForceDisplayMode(&new_desc);

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->ResizeTarget(&new_desc);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetContainingOutput(IDXGIOutput** ppOutput)
{
	LogInfo("D3D11SwapChain::GetContainingOutput(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetContainingOutput(ppOutput);
	LogInfo("  returns result = %#x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetFrameStatistics(DXGI_FRAME_STATISTICS* pStats)
{
	LogInfo("D3D11SwapChain::GetFrameStatistics(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetFrameStatistics(pStats);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetLastPresentCount(UINT* pLastPresentCount)
{
	LogInfo("D3D11SwapChain::GetLastPresentCount(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetLastPresentCount(pLastPresentCount);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

#pragma endregion IDXGISwapChain

#pragma region IDXGISwapChain1

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetDesc1(DXGI_SWAP_CHAIN_DESC1* pDesc)
{
	LogInfo("D3D11SwapChain::GetDesc1(%s@%p) called\n", type_name(this), this);

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->GetDesc1(pDesc);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	if (hr == S_OK)
	{
		if (pDesc) LogInfo("  returns Stereo = %d\n", pDesc->Stereo);
		if (pDesc) LogInfo("  returns Width = %d\n", pDesc->Width);
		if (pDesc) LogInfo("  returns Height = %d\n", pDesc->Height);
	}
	LogInfo("  returns result = %x\n", hr);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pDesc)
{
	LogInfo("D3D11SwapChain::GetFullscreenDesc(%s@%p) called\n", type_name(this), this);

	const HRESULT hr = _orig->GetFullscreenDesc(pDesc);
	if (hr == S_OK)
	{
		if (pDesc) LogInfo("  returns Windowed = %d\n", pDesc->Windowed);
		if (pDesc) LogInfo("  returns Refresh rate = %f\n",
			static_cast<float>(pDesc->RefreshRate.Numerator) / static_cast<float>(pDesc->RefreshRate.Denominator));
	}
	LogInfo("  returns result = %x\n", hr);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetHwnd(HWND* pHwnd)
{
	LogInfo("D3D11SwapChain::GetHwnd(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetHwnd(pHwnd);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetCoreWindow(REFIID refiid, void** ppUnk)
{
	LogInfo("D3D11SwapChain::GetCoreWindow(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(refiid).c_str());

	const HRESULT hr = _orig->GetCoreWindow(refiid, ppUnk);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}


// IDXGISwapChain1 requires the platform update, but will be the default
// swap chain we build whenever possible.
//
// ToDo: never seen this in action.  Setting to always log.  Once we see
// it in action and works OK, remove the gLogDebug sets, because debug log
// is too chatty for Present calls.

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::Present1(const UINT SyncInterval, const UINT PresentFlags, const DXGI_PRESENT_PARAMETERS* pPresentParameters)
{
	gLogDebug = true;

	LogDebug("D3D11SwapChain::Present1(%s@%p) called\n", type_name(this), this);
	LogDebug("  SyncInterval = %d\n", SyncInterval);
	LogDebug("  Flags = %d\n", PresentFlags);

	on_present(PresentFlags);

	assert(!g_in_dxgi_runtime);
	g_in_dxgi_runtime = true;
	const HRESULT hr = _orig->Present1(SyncInterval, PresentFlags, pPresentParameters);
	g_in_dxgi_runtime = false;
	mContext->mTracker.MarkAllUnknown();


	on_finish_present(hr, PresentFlags);

	LogDebug("  returns %x\n", hr);

	gLogDebug = false;
	return hr;
}

BOOL STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::IsTemporaryMonoSupported()
{
	LogInfo("D3D11SwapChain::IsTemporaryMonoSupported(%s@%p) called\n", type_name(this), this);
	const BOOL ret = _orig->IsTemporaryMonoSupported();
	LogInfo("  returns %d\n", ret);
	return ret;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetRestrictToOutput(IDXGIOutput** ppRestrictToOutput)
{
	LogInfo("D3D11SwapChain::GetRestrictToOutput(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetRestrictToOutput(ppRestrictToOutput);
	LogInfo("  returns result = %x, handle = %p\n", hr, *ppRestrictToOutput);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetBackgroundColor(const DXGI_RGBA* pColor)
{
	LogInfo("D3D11SwapChain::SetBackgroundColor(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->SetBackgroundColor(pColor);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetBackgroundColor(DXGI_RGBA* pColor)
{
	LogInfo("D3D11SwapChain::GetBackgroundColor(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetBackgroundColor(pColor);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetRotation(const DXGI_MODE_ROTATION Rotation)
{
	LogInfo("D3D11SwapChain::SetRotation(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->SetRotation(Rotation);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetRotation(DXGI_MODE_ROTATION* pRotation)
{
	LogInfo("D3D11SwapChain::GetRotation(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = _orig->GetRotation(pRotation);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

#pragma endregion IDXGISwapChain1

#pragma region IDXGISwapChain2

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetSourceSize(const UINT Width, const UINT Height)
{
	LogInfo("D3D11SwapChain2::SetSourceSize(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	LogInfo("  Width = %d\n", Width);
	LogInfo("  Height = %d\n", Height);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->SetSourceSize(Width, Height);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetSourceSize(UINT* pWidth, UINT* pHeight)
{
	LogInfo("D3D11SwapChain2::GetSourceSize(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->GetSourceSize(pWidth, pHeight);
	if (pWidth) LogInfo("  returns Width = %d\n", *pWidth);
	if (pHeight) LogInfo("  returns Height = %d\n", *pHeight);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetMaximumFrameLatency(const UINT MaxLatency)
{
	LogInfo("D3D11SwapChain2::SetMaximumFrameLatency(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->SetMaximumFrameLatency(MaxLatency);
	LogInfo("  MaxLatency = %d\n", MaxLatency);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetMaximumFrameLatency(UINT* pMaxLatency)
{
	LogInfo("D3D11SwapChain2::GetMaximumFrameLatency(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->GetMaximumFrameLatency(pMaxLatency);
	if (pMaxLatency) LogInfo("  returns MaxLatency = %d\n", *pMaxLatency);
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HANDLE  STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetFrameLatencyWaitableObject()
{
	LogInfo("D3D11SwapChain2::GetFrameLatencyWaitableObject(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	HANDLE h = static_cast<IDXGISwapChain2*>(_orig)->GetFrameLatencyWaitableObject();
	if (h)
		LogInfo("  returns HANDLE = %p\n", h);
	else
		LogInfo("  returns HANDLE = nullptr\n");
	return h;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetMatrixTransform(const DXGI_MATRIX_3X2_F* pMatrix)
{
	LogInfo("D3D11SwapChain2::SetMatrixTransform(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->SetMatrixTransform(pMatrix);
	if (pMatrix)
		LogInfo("  Matrix = [[%f, %f], [%f, %f], [%f, %f]]\n", pMatrix->_11, pMatrix->_12, pMatrix->_21, pMatrix->_22, pMatrix->_31, pMatrix->_32);
	else
		LogInfo("  Matrix = nullptr\n");
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetMatrixTransform(DXGI_MATRIX_3X2_F* pMatrix)
{
	LogInfo("D3D11SwapChain2::GetMatrixTransform(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<IDXGISwapChain2*>(_orig)->GetMatrixTransform(pMatrix);
	if (hr == S_OK)
	{
		if (pMatrix)
			LogInfo("  Matrix = [[%f, %f], [%f, %f], [%f, %f]]\n", pMatrix->_11, pMatrix->_12, pMatrix->_21, pMatrix->_22, pMatrix->_31, pMatrix->_32);
		else
			LogInfo("  Matrix = nullptr\n");
	}
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

#pragma endregion IDXGISwapChain2

#pragma region IDXGISwapChain3

UINT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::GetCurrentBackBufferIndex()
{
	LogInfo("D3D11SwapChain3::GetCurrentBackBufferIndex(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 3);
	const UINT index = static_cast<IDXGISwapChain3*>(_orig)->GetCurrentBackBufferIndex();
	LogInfo("  returns index = %u\n", index);
	return index;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::CheckColorSpaceSupport(const DXGI_COLOR_SPACE_TYPE ColorSpace, UINT* pColorSpaceSupport)
{
	LogInfo("D3D11SwapChain3::CheckColorSpaceSupport(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 3);
	const HRESULT hr = static_cast<IDXGISwapChain3*>(_orig)->CheckColorSpaceSupport(ColorSpace, pColorSpaceSupport);
	LogInfo("  ColorSpace = %d\n", static_cast<int>(ColorSpace));
	if (hr == S_OK)
	{
		if (pColorSpaceSupport) LogInfo("  Support flags = 0x%08X\n", *pColorSpaceSupport);
	}
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetColorSpace1(const DXGI_COLOR_SPACE_TYPE ColorSpace)
{
	LogInfo("D3D11SwapChain3::SetColorSpace1(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 3);

	assert(!g_in_dxgi_runtime);
	g_in_dxgi_runtime = true;
	const HRESULT hr = static_cast<IDXGISwapChain3*>(_orig)->SetColorSpace1(ColorSpace);
	g_in_dxgi_runtime = false;

	LogInfo("  ColorSpace = %d\n", static_cast<int>(ColorSpace));

	LogInfo("  returns result = %x\n", hr);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::ResizeBuffers1(const UINT BufferCount, const UINT Width, const UINT Height, const DXGI_FORMAT NewFormat, const UINT SwapChainFlags, const UINT* pCreationNodeMask, IUnknown* const* ppPresentQueue)
{
	LogInfo("D3D11SwapChain3::ResizeBuffers1(%s@%p) called\n", type_name(this), this);
	assert(_interface_version >= 3);

	ReleaseGameBackBufferBindings();

	const bool was_in_dxgi_runtime = g_in_dxgi_runtime;
	g_in_dxgi_runtime = true;
	const HRESULT hr = static_cast<IDXGISwapChain3*>(_orig)->ResizeBuffers1(BufferCount, Width, Height, NewFormat, SwapChainFlags, pCreationNodeMask, ppPresentQueue);
	g_in_dxgi_runtime = was_in_dxgi_runtime;

	LogInfo("  BufferCount = %d\n", static_cast<int>(BufferCount));
	LogInfo("  Width = %d\n", static_cast<int>(Width));
	LogInfo("  Height = %d\n", static_cast<int>(Height));
	LogInfo("  NewFormat = %d\n", static_cast<int>(NewFormat));
	LogInfo("  SwapChainFlags = 0x%08X\n", SwapChainFlags);
	if (pCreationNodeMask)
		LogInfo("  CreationNodeMask = 0x%08X\n", *pCreationNodeMask);
	else
		LogInfo("  CreationNodeMask = nullptr\n");
	if (ppPresentQueue && *ppPresentQueue)
		LogInfo("  PresentQueue ptr = %p\n", *ppPresentQueue);
	else
		LogInfo("  PresentQueue =  nullptr\n");
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

#pragma endregion IDXGISwapChain3

#pragma region IDXGISwapChain4

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11SwapChain::SetHDRMetaData(const DXGI_HDR_METADATA_TYPE Type, const UINT Size, void* pMetaData)
{
	LogInfo("D3D11SwapChain4::SetHDRMetaData(%s@%p) called\n", type_name(this), this);
	const HRESULT hr = static_cast<IDXGISwapChain4*>(_orig)->SetHDRMetaData(Type, Size, pMetaData);
	LogInfo("  Type = %d\n", static_cast<int>(Type));
	LogInfo("  Size = %d\n", static_cast<int>(Size));
	if (pMetaData)
		LogInfo("  MetaData ptr = %p\n", pMetaData);
	else
		LogInfo("  MetaData =  nullptr\n");
	LogInfo("  returns result = %x\n", hr);
	return hr;
}

#pragma endregion IDXGISwapChain4