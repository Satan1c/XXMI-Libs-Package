#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/D3D11Device.h"

#include <cassert>
#include <d3d11_4.h>

#include "com_ptr.hpp"
#include "com_utils.hpp"
#include "Platform/Windows/Os/ReShadeRuntime.hpp"

xxmi::d3d11::D3D11Device::D3D11Device(IDXGIAdapter* adapter, IDXGIDevice1* original_dxgi_device, ID3D11Device1* original) :
	DXGIDevice(adapter, original_dxgi_device),
	mContext(nullptr),
	mSwapChain(nullptr),
	mZBufferResourceView(0), mIniTexture(0), mIniResourceView(0), mPinkingShader(nullptr)
{
	_orig = original;

	COM_LOG_INFO("[D3D11Device][CREATE]: this=%p@%p adapter=%p dxgi_device=%p", this, _orig, adapter, original_dxgi_device);
}

xxmi::d3d11::D3D11Device::~D3D11Device()
{
	ClearInputLayoutCache();

	if (mPinkingShader)
	{
		const long result = mPinkingShader->Release();
		mPinkingShader = nullptr;
		LogInfo("  releasing pink mode pixel shader, result = %d\n", result);
	}

	if (mIniResourceView)
	{
		const long result = mIniResourceView->Release();
		mIniResourceView = 0;
		LogInfo("  releasing ini parameters resource view, result = %d\n", result);
	}

	if (mIniTexture)
	{
		const long result = mIniTexture->Release();
		mIniTexture = 0;
		LogInfo("  releasing iniparams texture, result = %d\n", result);
	}

	if (mContext != nullptr)
	{
		xxmi::d3d11::D3D11Context* const context = mContext;
		mContext = nullptr;

		context->ReleaseDeviceReference();
	}
}

bool xxmi::d3d11::D3D11Device::check_and_upgrade_interface(REFIID riid)
{
	static constexpr IID iid_lookup[] = {
		__uuidof(ID3D11Device),  // {DB6F6DDB-AC77-4E88-8253-819DF9BBF140}
		__uuidof(ID3D11Device1), // {A04BFB29-08EF-43D6-A49C-A9BDBDCBE686}
		__uuidof(ID3D11Device2), // {9D06DFFA-D1E5-4D07-83A8-1BB123F2F841}
		__uuidof(ID3D11Device3), // {A05C8C37-D2C6-4732-B3A0-9CE0B0DC9AE6}
		__uuidof(ID3D11Device4), // {8992AB71-02E6-4B8D-BA48-B056DCDA42C4}
		__uuidof(ID3D11Device5), // {8FFDE202-A0E7-45DF-9E01-E837801B5EA0}
	};

	for (unsigned short version = 0; version < std::size(iid_lookup); ++version)
	{
		if (riid != iid_lookup[version])
			continue;

		if (version > _interface_version)
		{
			CriticalSectionGuard(&G->locks.mCriticalSection);

			// Another thread may have upgraded while this one waited:
			if (version <= _interface_version)
				return true;

			IUnknown* new_interface = nullptr;
			if (FAILED(_orig->QueryInterface(riid, reinterpret_cast<void**>(&new_interface))))
				return false;
//#if RESHADE_VERBOSE_LOG
//			reshade::log::message(reshade::log::level::debug, "Upgrading ID3D11DeviceContext%hu object %p to ID3D11DeviceContext%hu.", _interface_version, this, version);
//#endif
			const ID3D11Device1* const previous = _orig;
			const unsigned short previous_version = _interface_version;

			_orig->Release();
			_orig = static_cast<ID3D11Device1*>(new_interface);
			_interface_version = version;

			COM_LOG_INFO("[D3D11Device][INTERFACE_UPGRADE]: ID3D11Device%hu -> ID3D11Device%hu (wrapper=%p original_before=%p original_after=%p)",
				static_cast<unsigned int>(previous_version), static_cast<unsigned int>(_interface_version), this, previous, _orig);
		}

		return true;
	}

	return false;
}

bool xxmi::d3d11::D3D11Device::TryAddRef(ULONG* ref_after, ULONG* ref_orig_after)
{
	// Caller must hold G->locks.mCriticalSection.
	if (_ref <= 0)
		return false;

	const ULONG ref_orig = _orig->AddRef();
	const LONG ref = InterlockedIncrement(&_ref);

	if (ref_after)
		*ref_after = static_cast<ULONG>(ref);

	if (ref_orig_after)
		*ref_orig_after = ref_orig;

	return true;
}

xxmi::d3d11::D3D11Device* xxmi::d3d11::D3D11Device::Lookup(IUnknown* device)
{
	if (!device)
		return nullptr;

	// Fast path for callers that already have the D3D11Device interface.
	xxmi::d3d11::D3D11Device* device_proxy = nullptr;
	if (SUCCEEDED(device->QueryInterface(__uuidof(xxmi::d3d11::D3D11Device), reinterpret_cast<void**>(&device_proxy))))
		return device_proxy; // QueryInterface already AddRef'd it.

	ID3D11Device* device11 = nullptr;
	if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device11))))
		return nullptr;

	ULONG ref_after = 0;
	ULONG ref_orig_after = 0;

	// GetPrivateData returns a raw pointer, not a COM reference.
	// Hold the lock until TryAddRef has safely acquired a live ref.
	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		UINT size = sizeof(device_proxy);
		const HRESULT hr = device11->GetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), &size, &device_proxy);

		if (FAILED(hr) || size != sizeof(device_proxy) || !device_proxy ||
			!device_proxy->TryAddRef(&ref_after, &ref_orig_after))
		{
			device_proxy = nullptr;
		}
	}

	device11->Release();

	if (!device_proxy)
		return nullptr;

	COM_LOG_INFO("[D3D11Device][REUSE]: ref=%lu ref_orig=%lu (source=private_data existing=%p@%p)",
		ref_after, ref_orig_after, device_proxy, device_proxy->GetPassThroughOrigDevice1());

	return device_proxy;
}

HRESULT xxmi::d3d11::D3D11Device::CreateOrGet(IUnknown* device, xxmi::d3d11::D3D11Device** ppDevice, IDXGIAdapter* adapter, IDXGIDevice1* original_dxgi_device)
{
	if (!ppDevice)
		return E_POINTER;

	*ppDevice = nullptr;

	if (!device)
		return E_INVALIDARG;

	if (xxmi::d3d11::D3D11Device* existing = Lookup(device))
	{
		*ppDevice = existing;
		return S_OK;
	}

	ID3D11Device* device11 = nullptr;
	HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&device11));
	if (FAILED(hr))
		return hr;

	// Recheck after obtaining the D3D11 interface. This narrows the race with
	// another entry point creating/registering the wrapper concurrently.
	if (xxmi::d3d11::D3D11Device* existing = Lookup(device11))
	{
		device11->Release();
		*ppDevice = existing;
		return S_OK;
	}

	ID3D11Device1* device1 = nullptr;
	hr = device11->QueryInterface(IID_PPV_ARGS(&device1));
	device11->Release();

	if (FAILED(hr))
		return hr;

	// The candidate takes ownership of the device reference.

	xxmi::d3d11::D3D11Device* candidate = new (std::nothrow) xxmi::d3d11::D3D11Device(adapter, original_dxgi_device, device1);
	if (!candidate)
	{
		device1->Release();
		return E_OUTOFMEMORY;
	}

	hr = candidate->Initialize();
	if (FAILED(hr))
	{
		COM_LOG_WARNING("[D3D11Device][INITIALIZE_FAILED]: hr=0x%08X (candidate=%p@%p)",
			static_cast<unsigned int>(hr), candidate, candidate->GetPassThroughOrigDevice1());
		candidate->Release();
		return hr;
	}

	xxmi::d3d11::D3D11Device* existing = nullptr;
	UINT size = sizeof(existing);

	ULONG ref_after = 0;
	ULONG ref_orig_after = 0;
	
	// Publish only after device resources and the immediate context have been initialized.
	// If another thread won the race, return that wrapper and discard this unpublished candidate.
	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		const HRESULT lookup_hr = candidate->_orig->GetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), &size, &existing);

		if (SUCCEEDED(lookup_hr) && size == sizeof(existing) && existing &&
			existing->TryAddRef(&ref_after, &ref_orig_after))
		{
			// Another thread registered a live wrapper first.
		}
		else
		{
			existing = nullptr;
			hr = candidate->_orig->SetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), sizeof(candidate), &candidate);

			if (SUCCEEDED(hr))
				candidate->mRegistered = true;
		}
	}

	if (existing)
	{
		COM_LOG_INFO("[D3D11Device][REUSE]: ref=%lu ref_orig=%lu (source=publish_race existing=%p@%p)",
			ref_after, ref_orig_after, existing, existing->GetPassThroughOrigDevice1());

		// Release the losing candidate outside the critical section.
		candidate->Release();

		*ppDevice = existing;
		return S_OK;
	}

	if (FAILED(hr))
	{
		COM_LOG_WARNING("[D3D11Device][REGISTER_FAILED]: hr=0x%08X (candidate=%p@%p)",
			static_cast<unsigned int>(hr), candidate, candidate->GetPassThroughOrigDevice1());
		candidate->Release();
		return hr;
	}

	*ppDevice = candidate; // Transfer the initial wrapper reference.
	return S_OK;
}

HRESULT xxmi::d3d11::D3D11Device::Initialize()
{
	// Device resources must exist before the context binds them.
	Create3DMigotoResources();
	return EnsureImmediateContext();
}

HRESULT xxmi::d3d11::D3D11Device::EnsureImmediateContext()
{
	// A per-function static lock serializes lazy creation.
	// The common path (where the factory already initialized the context) exits immediately.
	CriticalSectionGuard(&G->locks.mCriticalSection);

	if (mContext != nullptr)
		return S_OK;

	ID3D11DeviceContext1* originalContext1 = mOrigContext1;

	if (originalContext1 == nullptr)
	{
		ID3D11DeviceContext* originalContext = nullptr;
		_orig->GetImmediateContext(&originalContext);

		if (originalContext == nullptr)
			return E_FAIL;

		analyse_iunknown(originalContext);

		const HRESULT query_hr = originalContext->QueryInterface(IID_PPV_ARGS(&originalContext1));

		if (SUCCEEDED(query_hr))
			originalContext->Release();
		else
			originalContext1 = reinterpret_cast<ID3D11DeviceContext1*>(originalContext);
	}

	xxmi::d3d11::D3D11Context* context = xxmi::d3d11::D3D11Context::Create(_orig, originalContext1, this, true);

	if (context == nullptr)
	{
		originalContext1->Release();
		mOrigContext1 = nullptr;

		COM_LOG_WARNING("[D3D11Device][CONTEXT_CREATE_FAILED] wrapper=%p original=%p", this, _orig);

		return E_OUTOFMEMORY;
	}

	// D3D11Context now owns the native immediate-context reference.
	mContext = context;
	mOrigContext1 = nullptr;

	return S_OK;
}

// Save reference to corresponding D3D11Context during CreateDevice, needed for GetImmediateContext.

void xxmi::d3d11::D3D11Device::SetD3D11Context(xxmi::d3d11::D3D11Context *pContext)
{
	mContext = pContext;
}

xxmi::d3d11::D3D11Context* xxmi::d3d11::D3D11Device::GetD3D11Context()
{
	LogInfo("D3D11Device::GetD3D11Context returns %p\n", mContext);
	return mContext;
}

void xxmi::d3d11::D3D11Device::SetSwapChain(xxmi::d3d11::D3D11SwapChain *pSwapChain)
{
	mSwapChain = pSwapChain;
}

xxmi::d3d11::D3D11SwapChain* xxmi::d3d11::D3D11Device::GetSwapChain()
{
	return mSwapChain;
}

// Use this one when you specifically don't want calls through this object to
// ever go back into 3DMigoto. If hooking is disabled this is identical to the
// above, but when hooking this will be the trampoline object instead:
ID3D11Device1* xxmi::d3d11::D3D11Device::GetPassThroughOrigDevice1()
{
	return _orig;
}

ID3D11DeviceContext1* xxmi::d3d11::D3D11Device::GetPassThroughOrigContext1()
{
	if (mContext)
		return mContext->GetPassThroughOrigContext1();

	return mOrigContext1;
}

#pragma region IUnknown

ULONG STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::AddRef()
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const ULONG ref_orig = _orig->AddRef();
	const ULONG ref = InterlockedIncrement(&_ref);
	//LogDebug("[D3D11Device]: AddRef(%p) -> ref=%lu ref_orig=%lu (this=%p@%p)", this, ref, ref_orig, this, _orig);
	return ref;
}

ULONG STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::Release()
{
	void* const wrapper = this;
	ID3D11Device1* const orig = _orig;
	LONG ref = 0;

	HRESULT unregister_hr = S_OK;
	bool unregister_attempted = false;
	DeviceShaders shaders;

	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		ref = InterlockedDecrement(&_ref);

		if (ref == 0 && mRegistered)
		{
			xxmi::d3d11::D3D11Device* registered = nullptr;
			UINT size = sizeof(registered);

			if (SUCCEEDED(orig->GetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), &size, &registered)) &&
				size == sizeof(registered) &&
				registered == this)
			{
				// The registration identifies the device's shaders, so take them before it goes:
				shaders = TakeDeviceShaders(this);

				unregister_attempted = true;
				unregister_hr = orig->SetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), 0, nullptr);
			}

			mRegistered = false;
		}
	}

	if (unregister_attempted && FAILED(unregister_hr))
	{
		COM_LOG_ERROR("[D3D11Device][UNREGISTER_FAILED]: hr=0x%08X (this=%p@%p)",
			static_cast<unsigned int>(unregister_hr), wrapper, orig);
	}

	if (ref != 0)
	{
		const ULONG ref_orig = orig->Release();
		//LogDebug("[D3D11Device]: Release(%p) -> ref=%ld ref_orig=%lu (this=%p@%p)\n", wrapper, ref, ref_orig, wrapper, orig);
		return static_cast<ULONG>(ref);
	}

	ReleaseDeviceShaders(std::move(shaders));

	// The destructor may release the immediate context wrapper.
	delete this;

	const ULONG ref_orig = orig->Release();

	COM_LOG_INFO("[D3D11Device][DESTROY]: ref=0 ref_orig=%lu (this=%p@%p)", ref_orig, wrapper, orig);

	return 0;
}

// If called with IDXGIDevice, that's the game trying to access the original DXGIFactory to 
// get access to the swap chain.  We need to return a DXGIDevice so that we can get 
// access to that swap chain.
// 
// This is the 'secret' path to getting the DXGIFactory and thus the swap chain, without
// having to go direct to DXGI calls. As described:
// https://msdn.microsoft.com/en-us/library/windows/desktop/bb174535(v=vs.85).aspx
//
// This technique is used in Mordor for sure, and very likely others.
//
// Next up, it seems that we also need to handle a QueryInterface(IDXGIDevice1), as
// WatchDogs uses that call.  Another oddity: this device is called to return the
// same device. ID3D11Device->QueryInterface(ID3D11Device).  No idea why, but we
// need to return our wrapped version.
// 
// 1-4-18: No longer using this technique, we have a direct hook on CreateSwapChain,
// which will catch all variants. But leaving documentation for awhile.

// New addition, we need to also look for QueryInterface casts to different types.
// In Dragon Age, it seems clear that they are upcasting their ID3D11Device to an
// ID3D11Device1, and if we don't wrap that, we have an object leak where they can bypass us.
//
// Initial call needs to be LogDebug, because this is otherwise far to chatty in the
// log.  That can be kind of misleading, so careful with missing log info. To
// keep it consistent, all normal cases will be LogDebug, error states are LogInfo.

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::QueryInterface(REFIID riid, void** ppvObj)
{
	if (!ppvObj)
	{
		LogDebug("[D3D11Device]: QueryInterface(%s) -> NULL_OUTPUT_POINTER (hr=0x%08X via=error this=%p@%p)\n",
			NameFromIID(riid).c_str(), static_cast<unsigned int>(E_POINTER), this, _orig);
		return E_POINTER;
	}

	*ppvObj = nullptr;

	if (riid == __uuidof(xxmi::d3d11::D3D11Device))
	{
		AddRef();
		*ppvObj = this;
		LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=wrapper this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// Do not proxy calls coming from DXGI
	// The 'IDXGIOutput1::DuplicateOutput' implementation for example queries the device, then gets the adapter from the device and attempts to call an internal function on that adapter object, which crashes if it is the proxied object
	extern std::filesystem::path get_system_path();
	if (HMODULE return_module = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(_ReturnAddress()), &return_module) &&
		return_module == GetModuleHandleW((get_system_path() / L"dxgi.dll").c_str()))
	{
		const HRESULT hr = _orig->QueryInterface(riid, ppvObj);
		LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=dxgi_original this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(hr), this, _orig);
		return hr;
	}

	if (check_and_upgrade_interface(riid))
	{
		// The Microsoft Media Foundation library unfortunately checks that the device pointers of the different D3D11 video interfaces it uses match
		// Since the D3D11 video interfaces ('ID3D11VideoContext' etc.) are not hooked, they return a pointer to the original device when queried via 'GetDevice', rather than this proxy one
		// To make things work, return a pointer to the original device here too, but only when video support is enabled and therefore it is possible this device was created by the Microsoft Media Foundation library
		if (riid == __uuidof(ID3D11Device) &&
			_orig->GetCreationFlags() & D3D11_CREATE_DEVICE_VIDEO_SUPPORT)
		{
			_orig->AddRef();
			*ppvObj = _orig;
			LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=video_original this=%p@%p)\n",
				NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		}
		else
		{
			AddRef();
			*ppvObj = static_cast<ID3D11Device5*>(this);
			LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=wrapper this=%p@%p)\n",
				NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		}
		return S_OK;
	}

	// Note: Objects must have an identity, so use DXGIDevice for IID_IUnknown
	// See https://docs.microsoft.com/windows/desktop/com/rules-for-implementing-queryinterface
	if (DXGIDevice::check_and_upgrade_interface(riid))
	{
		AddRef();
		*ppvObj = static_cast<IDXGIDevice1*>(this);
		LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=dxgi_wrapper this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// Interface ID to query the original object from a proxy object
	if (riid == IID_UnwrappedObject)
	{
		_orig->AddRef();
		*ppvObj = _orig;
		LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=unwrapped_original this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// The upgrade above failed, so the original does not support these either:
	if (riid == __uuidof(ID3D11Device2) ||
		riid == __uuidof(ID3D11Device3) ||
		riid == __uuidof(ID3D11Device4) ||
		riid == __uuidof(ID3D11Device5))
	{
		LogDebug("[D3D11Device]: QueryInterface(%s) -> NOT_SUPPORTED (hr=0x%08X via=blocked this=%p@%p)\n",
			NameFromIID(riid).c_str(), static_cast<unsigned int>(E_NOINTERFACE), this, _orig);
		return E_NOINTERFACE;
	}

	// Unimplemented interfaces:
	//   ID3D11Debug        {79CF2233-7536-4948-9D36-1E4692DC5760}
	//   ID3D11InfoQueue    {6543DBB6-1B48-42F5-AB82-E97EC74326F6}
	//   ID3D11Multithread  {9B7E4E00-342C-4106-A19F-4F2704F689F0}
	//   ID3D11VideoDevice  {10EC4D5B-975A-4689-B9E4-D0AAC30FE333}
	//   ID3D11VideoDevice1 {29DA1D51-1321-4454-804B-F5FC9F861F0F}
	//
	//   ID3D11VideoDevice2 {59C0CB01-35F0-4A70-8F67-87905C906A53}

	const HRESULT hr = _orig->QueryInterface(riid, ppvObj);
	LogDebug("[D3D11Device]: QueryInterface(%s) -> %p (hr=0x%08X via=original this=%p@%p)\n",
		NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(hr), this, _orig);

	return hr;
}

#pragma endregion IUnknown

#pragma region ID3D11Device

// These are the boilerplate routines that are necessary to pass through any calls to these to Direct3D.
// Since Direct3D does not have proper objects, we can't rely on super class calls.

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateRenderTargetView(ID3D11Resource *pResource, const D3D11_RENDER_TARGET_VIEW_DESC *pDesc, ID3D11RenderTargetView **ppRTView)
{
	LogDebug("D3D11Device::CreateRenderTargetView(%s@%p)\n", type_name(this), this);
	return _orig->CreateRenderTargetView(pResource, pDesc, ppRTView);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDepthStencilView(ID3D11Resource *pResource, const D3D11_DEPTH_STENCIL_VIEW_DESC *pDesc, ID3D11DepthStencilView **ppDepthStencilView)
{
	LogDebug("D3D11Device::CreateDepthStencilView(%s@%p)\n", type_name(this), this);
	return _orig->CreateDepthStencilView(pResource, pDesc, ppDepthStencilView);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateClassLinkage(ID3D11ClassLinkage **ppLinkage)
{
	return _orig->CreateClassLinkage(ppLinkage);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateBlendState(const D3D11_BLEND_DESC *pBlendStateDesc, ID3D11BlendState **ppBlendState)
{
	return _orig->CreateBlendState(pBlendStateDesc, ppBlendState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC *pDepthStencilDesc, ID3D11DepthStencilState **ppDepthStencilState)
{
	return _orig->CreateDepthStencilState(pDepthStencilDesc, ppDepthStencilState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateSamplerState(const D3D11_SAMPLER_DESC *pSamplerDesc, ID3D11SamplerState **ppSamplerState)
{
	return _orig->CreateSamplerState(pSamplerDesc, ppSamplerState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateQuery(const D3D11_QUERY_DESC *pQueryDesc, ID3D11Query **ppQuery)
{
	const HRESULT hr = _orig->CreateQuery(pQueryDesc, ppQuery);
	if (G->hunting.hunting && SUCCEEDED(hr) && ppQuery && *ppQuery)
		G->resources_d3d11.mQueryTypes[*ppQuery] = AsyncQueryType::QUERY;
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreatePredicate(const D3D11_QUERY_DESC *pPredicateDesc, ID3D11Predicate **ppPredicate)
{
	const HRESULT hr = _orig->CreatePredicate(pPredicateDesc, ppPredicate);
	if (G->hunting.hunting && SUCCEEDED(hr) && ppPredicate && *ppPredicate)
		G->resources_d3d11.mQueryTypes[*ppPredicate] = AsyncQueryType::PREDICATE;
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateCounter(const D3D11_COUNTER_DESC *pCounterDesc, ID3D11Counter **ppCounter)
{
	const HRESULT hr = _orig->CreateCounter(pCounterDesc, ppCounter);
	if (G->hunting.hunting && SUCCEEDED(hr) && ppCounter && *ppCounter)
		G->resources_d3d11.mQueryTypes[*ppCounter] = AsyncQueryType::COUNTER;
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::OpenSharedResource(const HANDLE hResource, REFIID ReturnedInterface, void **ppResource)
{
	return _orig->OpenSharedResource(hResource, ReturnedInterface, ppResource);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckFormatSupport(const DXGI_FORMAT Format, UINT *pFormatSupport)
{
	return _orig->CheckFormatSupport(Format, pFormatSupport);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckMultisampleQualityLevels(const DXGI_FORMAT Format, const UINT SampleCount, UINT *pNumQualityLevels)
{
	return _orig->CheckMultisampleQualityLevels(Format, SampleCount, pNumQualityLevels);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckCounterInfo(D3D11_COUNTER_INFO *pCounterInfo)
{
	return _orig->CheckCounterInfo(pCounterInfo);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckCounter(const D3D11_COUNTER_DESC *pDesc, D3D11_COUNTER_TYPE *pType, UINT *pActiveCounters, const LPSTR szName, UINT *pNameLength, const LPSTR szUnits, UINT *pUnitsLength, const LPSTR szDescription, UINT *pDescriptionLength)
{
	return _orig->CheckCounter(pDesc, pType, pActiveCounters, szName, pNameLength, szUnits,
		pUnitsLength, szDescription, pDescriptionLength);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckFeatureSupport(const D3D11_FEATURE Feature, void *pFeatureSupportData, const UINT FeatureSupportDataSize)
{
	return _orig->CheckFeatureSupport(Feature, pFeatureSupportData, FeatureSupportDataSize);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetPrivateData(REFGUID guid, UINT *pDataSize, void *pData)
{
	return _orig->GetPrivateData(guid, pDataSize, pData);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::SetPrivateData(REFGUID guid, const UINT DataSize, const void *pData)
{
	return _orig->SetPrivateData(guid, DataSize, pData);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::SetPrivateDataInterface(REFGUID guid, const IUnknown *pData)
{
	LogInfo("D3D11Device::SetPrivateDataInterface(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(guid).c_str());

	return _orig->SetPrivateDataInterface(guid, pData);
}

// Doesn't seem like any games use this, but might be something we need to
// return only DX11.

D3D_FEATURE_LEVEL STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetFeatureLevel()
{
	const D3D_FEATURE_LEVEL featureLevel = _orig->GetFeatureLevel();

	LogDebug("D3D11Device::GetFeatureLevel(%s@%p) returns FeatureLevel:%x\n", type_name(this), this, featureLevel);
	return featureLevel;
}

UINT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetCreationFlags()
{
	return _orig->GetCreationFlags();
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetDeviceRemovedReason()
{
	return _orig->GetDeviceRemovedReason();
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::SetExceptionMode(const UINT RaiseFlags)
{
	return _orig->SetExceptionMode(RaiseFlags);
}

UINT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetExceptionMode()
{
	return _orig->GetExceptionMode();
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateRasterizerState(const D3D11_RASTERIZER_DESC *pRasterizerDesc, ID3D11RasterizerState **ppRasterizerState)
{
	HRESULT hr;

	if (pRasterizerDesc) LogDebug("D3D11Device::CreateRasterizerState called with\n"
		"  FillMode = %d, CullMode = %d, DepthBias = %d, DepthBiasClamp = %f, SlopeScaledDepthBias = %f,\n"
		"  DepthClipEnable = %d, ScissorEnable = %d, MultisampleEnable = %d, AntialiasedLineEnable = %d\n",
		pRasterizerDesc->FillMode, pRasterizerDesc->CullMode, pRasterizerDesc->DepthBias, pRasterizerDesc->DepthBiasClamp,
		pRasterizerDesc->SlopeScaledDepthBias, pRasterizerDesc->DepthClipEnable, pRasterizerDesc->ScissorEnable,
		pRasterizerDesc->MultisampleEnable, pRasterizerDesc->AntialiasedLineEnable);

	if (G->runtime.SCISSOR_DISABLE && pRasterizerDesc && pRasterizerDesc->ScissorEnable)
	{
		LogDebug("  disabling scissor mode.\n");
		const_cast<D3D11_RASTERIZER_DESC*>(pRasterizerDesc)->ScissorEnable = FALSE;
	}

	hr = _orig->CreateRasterizerState(pRasterizerDesc, ppRasterizerState);

	LogDebug("  returns result = %x\n", hr);
	return hr;
}

// This method creates a Context, and we want to return our wrapped version as the result.
// The method signature requires an ID3D11DeviceContext, but we return our D3D11Context.

// A deferred context is for multithreading part of the drawing. 

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDeferredContext(const UINT ContextFlags, ID3D11DeviceContext **ppDeferredContext)
{
	LogInfo("D3D11Device::CreateDeferredContext(%s@%p) called with flags = %#x, ptr:%p\n", 
		type_name(this), this, ContextFlags, ppDeferredContext);

	const HRESULT hr = _orig->CreateDeferredContext(ContextFlags, ppDeferredContext);
	if (FAILED(hr))
	{
		LogInfo("  failed result = %x for %p\n", hr, ppDeferredContext);
		return hr;
	}

	if (ppDeferredContext != nullptr && *ppDeferredContext != nullptr)
	{
		analyse_iunknown(*ppDeferredContext);

		ID3D11DeviceContext1* origContext1 = nullptr;
		const HRESULT res = (*ppDeferredContext)->QueryInterface(IID_PPV_ARGS(&origContext1));

		if (SUCCEEDED(res))
			(*ppDeferredContext)->Release();
		else
			origContext1 = reinterpret_cast<ID3D11DeviceContext1*>(*ppDeferredContext);

		xxmi::d3d11::D3D11Context* context = xxmi::d3d11::D3D11Context::Create(_orig, origContext1, this, false);

		if (context == nullptr)
		{
			origContext1->Release();
			*ppDeferredContext = nullptr;
			return E_OUTOFMEMORY;
		}

		*ppDeferredContext = context;
		LogInfo("  created D3D11Context(%s@%p) wrapping deferred context %p\n", type_name(context), context, origContext1);
	}

	LogInfo("  returns result = %x for %p\n", hr, *ppDeferredContext);
	return hr;
}

// A variant where we want to return a D3D11Context instead of the real one.
// Creating a new D3D11Context is not correct here,
// because we need to provide the one created originally with the device.

// This is a main way to get the context when you only have the device.
// There is only one immediate context per device, so if they are requesting
// it, we need to return them the D3D11Context.
// 
// It is apparently possible for poorly written games to call this function
// with null as the ppImmediateContext. This not an optional parameter, and
// that call makes no sense, but apparently happens if they pass null to
// CreateDeviceAndSwapChain for ImmediateContext.  A bug in an older SDK.
// WatchDogs seems to do this. 
// 
// Also worth noting here is that by not calling through to GetImmediateContext
// we did not properly account for references.
// "The GetImmediateContext method increments the reference count of the immediate context by one. "
//
// Fairly common to see this called all the time, so switching to LogDebug for
// this as a way to trim down normal log.

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetImmediateContext(ID3D11DeviceContext **ppImmediateContext)
{
	LogDebug("D3D11Device::GetImmediateContext(%s@%p) called with:%p\n",
		type_name(this), this, ppImmediateContext);

	if (ppImmediateContext == nullptr)
	{
		LogInfo("  *** no return possible, nullptr input.\n");
		return;
	}

	if (FAILED(EnsureImmediateContext()))
	{
		LogInfo("*** D3D11Context missing at D3D11Device::GetImmediateContext\n");
		*ppImmediateContext = nullptr;
		return;
	}

	mContext->AddRef();
	*ppImmediateContext = static_cast<ID3D11DeviceContext*>(mContext);
	LogDebug("  returns handle = %p\n", *ppImmediateContext);
}

#pragma endregion ID3D11Device

#pragma region ID3D11Device1

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetImmediateContext1(ID3D11DeviceContext1 **ppImmediateContext)
{
	LogInfo("D3D11Device::GetImmediateContext1(%s@%p) called with:%p\n",
		type_name(this), this, ppImmediateContext);

	if (ppImmediateContext == nullptr)
	{
		LogInfo("  *** no return possible, nullptr input.\n");
		return;
	}

	if (FAILED(EnsureImmediateContext()))
	{
		LogInfo("*** D3D11Context1 missing at D3D11Device::GetImmediateContext1\n");
		*ppImmediateContext = nullptr;
		return;
	}

	mContext->AddRef();
	*ppImmediateContext = static_cast<ID3D11DeviceContext1*>(mContext);
	LogInfo("  returns handle = %p\n", *ppImmediateContext);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDeferredContext1(const UINT ContextFlags, ID3D11DeviceContext1 **ppDeferredContext)
{
	LogInfo("D3D11Device::CreateDeferredContext1(%s@%p) called with flags = %#x, ptr:%p\n",
		type_name(this), this, ContextFlags, ppDeferredContext);

	const HRESULT hr = _orig->CreateDeferredContext1(ContextFlags, ppDeferredContext);
	if (FAILED(hr))
	{
		LogInfo("  failed result = %x for %p\n", hr, ppDeferredContext);
		return hr;
	}

	if (ppDeferredContext != nullptr && *ppDeferredContext != nullptr)
	{
		analyse_iunknown(*ppDeferredContext);

		ID3D11DeviceContext1* origContext1 = *ppDeferredContext;
		xxmi::d3d11::D3D11Context* context = xxmi::d3d11::D3D11Context::Create(_orig, origContext1, this, false);

		if (context == nullptr)
		{
			origContext1->Release();
			*ppDeferredContext = nullptr;
			return E_OUTOFMEMORY;
		}

		*ppDeferredContext = context;

		LogInfo("  created D3D11Context(%s@%p) wrapping deferred context %p\n", type_name(context), context, origContext1);
	}

	LogInfo("  returns result = %x for %p\n", hr, *ppDeferredContext);
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateBlendState1(const D3D11_BLEND_DESC1 *pBlendStateDesc, ID3D11BlendState1 **ppBlendState)
{
	return _orig->CreateBlendState1(pBlendStateDesc, ppBlendState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateRasterizerState1(const D3D11_RASTERIZER_DESC1 *pRasterizerDesc, ID3D11RasterizerState1 **ppRasterizerState)
{
	return _orig->CreateRasterizerState1(pRasterizerDesc, ppRasterizerState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDeviceContextState(const UINT Flags, const D3D_FEATURE_LEVEL *pFeatureLevels, const UINT FeatureLevels, const UINT SDKVersion, REFIID EmulatedInterface, D3D_FEATURE_LEVEL *pChosenFeatureLevel, ID3DDeviceContextState **ppContextState)
{
	return _orig->CreateDeviceContextState(Flags, pFeatureLevels, FeatureLevels, SDKVersion, EmulatedInterface, pChosenFeatureLevel, ppContextState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::OpenSharedResource1(const HANDLE hResource, REFIID returnedInterface, void **ppResource)
{
	return _orig->OpenSharedResource1(hResource, returnedInterface, ppResource);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::OpenSharedResourceByName(const LPCWSTR lpName, const DWORD dwDesiredAccess, REFIID returnedInterface, void **ppResource)
{
	return _orig->OpenSharedResourceByName(lpName, dwDesiredAccess, returnedInterface, ppResource);
}

#pragma endregion ID3D11Device1

#pragma region ID3D11Device2

template <typename Context>
void xxmi::d3d11::D3D11Device::GetImmediateContextAs(Context **ppImmediateContext)
{
	if (ppImmediateContext == nullptr)
	{
		LogInfo("  *** no return possible, nullptr input.\n");
		return;
	}

	*ppImmediateContext = nullptr;

	if (FAILED(EnsureImmediateContext()))
	{
		LogInfo("*** D3D11Context missing at D3D11Device::GetImmediateContextAs\n");
		return;
	}

	// QueryInterface upgrades the wrapper, which GetImmediateContext1 does not need:
	const HRESULT hr = mContext->QueryInterface(IID_PPV_ARGS(ppImmediateContext));

	LogDebug("  returns result = %x, handle = %p\n", hr, *ppImmediateContext);
}

template <typename Context>
HRESULT xxmi::d3d11::D3D11Device::CreateDeferredContextAs(const UINT ContextFlags, Context **ppDeferredContext)
{
	// Only validates the flags:
	if (ppDeferredContext == nullptr)
		return _orig->CreateDeferredContext1(ContextFlags, nullptr);

	*ppDeferredContext = nullptr;

	ID3D11DeviceContext1* context1 = nullptr;
	HRESULT hr = CreateDeferredContext1(ContextFlags, &context1);
	if (FAILED(hr))
		return hr;

	hr = context1->QueryInterface(IID_PPV_ARGS(ppDeferredContext));
	context1->Release();

	return hr;
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetImmediateContext2(ID3D11DeviceContext2 **ppImmediateContext)
{
	LogDebug("D3D11Device::GetImmediateContext2(%s@%p) called with:%p\n",
		type_name(this), this, ppImmediateContext);
	assert(_interface_version >= 2);

	GetImmediateContextAs(ppImmediateContext);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDeferredContext2(const UINT ContextFlags, ID3D11DeviceContext2 **ppDeferredContext)
{
	assert(_interface_version >= 2);
	return CreateDeferredContextAs(ContextFlags, ppDeferredContext);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetResourceTiling(ID3D11Resource *pTiledResource, UINT *pNumTilesForEntireResource, D3D11_PACKED_MIP_DESC *pPackedMipDesc, D3D11_TILE_SHAPE *pStandardTileShapeForNonPackedMips, UINT *pNumSubresourceTilings, const UINT FirstSubresourceTilingToGet, D3D11_SUBRESOURCE_TILING *pSubresourceTilingsForNonPackedMips)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11Device2*>(_orig)->GetResourceTiling(pTiledResource, pNumTilesForEntireResource, pPackedMipDesc,
		pStandardTileShapeForNonPackedMips, pNumSubresourceTilings, FirstSubresourceTilingToGet, pSubresourceTilingsForNonPackedMips);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CheckMultisampleQualityLevels1(const DXGI_FORMAT Format, const UINT SampleCount, const UINT Flags, UINT *pNumQualityLevels)
{
	assert(_interface_version >= 2);
	return static_cast<ID3D11Device2*>(_orig)->CheckMultisampleQualityLevels1(Format, SampleCount, Flags, pNumQualityLevels);
}

#pragma endregion ID3D11Device2

#pragma region ID3D11Device3

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateRasterizerState2(const D3D11_RASTERIZER_DESC2 *pRasterizerDesc, ID3D11RasterizerState2 **ppRasterizerState)
{
	assert(_interface_version >= 3);
	ID3D11Device3* const device3 = static_cast<ID3D11Device3*>(_orig);

	if (!G->runtime.SCISSOR_DISABLE || !pRasterizerDesc || !pRasterizerDesc->ScissorEnable)
		return device3->CreateRasterizerState2(pRasterizerDesc, ppRasterizerState);

	LogDebug("  disabling scissor mode.\n");
	D3D11_RASTERIZER_DESC2 newDesc = *pRasterizerDesc;
	newDesc.ScissorEnable = FALSE;

	return device3->CreateRasterizerState2(&newDesc, ppRasterizerState);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateRenderTargetView1(ID3D11Resource *pResource, const D3D11_RENDER_TARGET_VIEW_DESC1 *pDesc1, ID3D11RenderTargetView1 **ppRTView1)
{
	LogDebug("D3D11Device::CreateRenderTargetView1(%s@%p)\n", type_name(this), this);
	assert(_interface_version >= 3);
	return static_cast<ID3D11Device3*>(_orig)->CreateRenderTargetView1(pResource, pDesc1, ppRTView1);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateQuery1(const D3D11_QUERY_DESC1 *pQueryDesc1, ID3D11Query1 **ppQuery1)
{
	assert(_interface_version >= 3);
	const HRESULT hr = static_cast<ID3D11Device3*>(_orig)->CreateQuery1(pQueryDesc1, ppQuery1);
	if (G->hunting.hunting && SUCCEEDED(hr) && ppQuery1 && *ppQuery1)
		G->resources_d3d11.mQueryTypes[*ppQuery1] = AsyncQueryType::QUERY;
	return hr;
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::GetImmediateContext3(ID3D11DeviceContext3 **ppImmediateContext)
{
	LogDebug("D3D11Device::GetImmediateContext3(%s@%p) called with:%p\n",
		type_name(this), this, ppImmediateContext);
	assert(_interface_version >= 3);

	GetImmediateContextAs(ppImmediateContext);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDeferredContext3(const UINT ContextFlags, ID3D11DeviceContext3 **ppDeferredContext)
{
	assert(_interface_version >= 3);
	return CreateDeferredContextAs(ContextFlags, ppDeferredContext);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::ReadFromSubresource(void *pDstData, const UINT DstRowPitch, const UINT DstDepthPitch, ID3D11Resource *pSrcResource, const UINT SrcSubresource, const D3D11_BOX *pSrcBox)
{
	assert(_interface_version >= 3);
	static_cast<ID3D11Device3*>(_orig)->ReadFromSubresource(pDstData, DstRowPitch, DstDepthPitch, pSrcResource, SrcSubresource, pSrcBox);
}

#pragma endregion ID3D11Device3

#pragma region ID3D11Device4

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::RegisterDeviceRemovedEvent(const HANDLE hEvent, DWORD *pdwCookie)
{
	assert(_interface_version >= 4);
	return static_cast<ID3D11Device4*>(_orig)->RegisterDeviceRemovedEvent(hEvent, pdwCookie);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::UnregisterDeviceRemoved(const DWORD dwCookie)
{
	assert(_interface_version >= 4);
	static_cast<ID3D11Device4*>(_orig)->UnregisterDeviceRemoved(dwCookie);
}

#pragma endregion ID3D11Device4

#pragma region ID3D11Device5

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::OpenSharedFence(const HANDLE hFence, REFIID ReturnedInterface, void **ppFence)
{
	assert(_interface_version >= 5);
	return static_cast<ID3D11Device5*>(_orig)->OpenSharedFence(hFence, ReturnedInterface, ppFence);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateFence(const UINT64 InitialValue, const D3D11_FENCE_FLAG Flags, REFIID ReturnedInterface, void **ppFence)
{
	assert(_interface_version >= 5);
	return static_cast<ID3D11Device5*>(_orig)->CreateFence(InitialValue, Flags, ReturnedInterface, ppFence);
}

#pragma endregion ID3D11Device5
