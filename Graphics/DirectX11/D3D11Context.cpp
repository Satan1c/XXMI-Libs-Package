// Wrapper for the ID3D11DeviceContext up to ID3D11DeviceContext4.
//
// Object				OS				D3D11 version	Feature level
// ID3D11DeviceContext	Win7			11.0			11.0
// ID3D11DeviceContext1	Platform update	11.1			11.1
// ID3D11DeviceContext2	Win8.1			11.2
// ID3D11DeviceContext3					11.3

// This gives us access to every D3D11 call for a Context, and override the pieces needed.
// Hierarchy:
//  D3D11Context <- ID3D11DeviceContext4 <- ... <- ID3D11DeviceContext1 <- ID3D11DeviceContext <- ID3D11DeviceChild <- IUnknown

#include <cassert>
#include <d3d11_4.h>

#include "Graphics/DirectX11/Diagnostics/Hunting.h"

#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"

#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/Diagnostics/FrameAnalysis.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Resources/D3D11ReadbackRing.h"
#include "Platform/Windows/Os/ReShadeRuntime.hpp"
#include "Platform/Windows/Os/System.h"
#include "com_ptr.hpp"
#include "com_utils.hpp"

// -----------------------------------------------------------------------------------------------

static xxmi::d3d11::D3D11Context* CreateContextWrapper(ID3D11Device1 *pDevice1, ID3D11DeviceContext1 *pContext1)
{
	// We can either create a straight D3D11Context,
	// or a souped up FrameAnalysisContext that provides more functionality,
	// at the cost of a slight performance penalty that may marginally
	// (1fps) reduces the framerate in CPU bound games. We can't change this decision later,
	// so we need to decide here and now which it will be,
	// and a game restart will be required to change this.
	//
	// FrameAnalysisContext provides two similar, but separate features -
	// it provides the frame analysis log activated with the F8 key, and
	// can log all calls on the context to the debug log. Therefore, if
	// debug logging is enabled we clearly need the FrameAnalysisContext.
	//
	// Without the debug log we use hunting to decide whether to use the
	// FrameAnalysisContext or not - generally speaking we aim to allow
	// most of the d3dx.ini options to be changed live (where possible) if
	// hunting is enabled (=1 or 2), and that includes enabling and
	// disabling frame analysis on the fly, so if we keyed this off
	// analyse_frame instead of hunting we would be preventing that for no
	// good reason.
	//
	// It's also worth remembering that the frame_analysis key binding only
	// works when hunting=1 (partially as a safety measure, partially
	// because frame analysis resource dumping still has some dependencies
	// on stat collection), so G->hunting.hunting is already a pre-requisite for frame analysis:
	if (G->hunting.hunting || gLogDebug) {
		LogInfo("  Creating FrameAnalysisContext\n");
		return new FrameAnalysisContext(pDevice1, pContext1);
	}

	LogInfo("  Creating D3D11Context - frame analysis log will not be available\n");
	return new xxmi::d3d11::D3D11Context(pDevice1, pContext1);
}

xxmi::d3d11::D3D11Context* xxmi::d3d11::D3D11Context::Create(ID3D11Device1* pDevice1, ID3D11DeviceContext1* pContext1, xxmi::d3d11::D3D11Device* pDevice, const bool immediate)
{
	if (pDevice1 == nullptr || pContext1 == nullptr || pDevice == nullptr)
		return nullptr;

	const D3D11_DEVICE_CONTEXT_TYPE type = pContext1->GetType();

	xxmi::d3d11::D3D11Context* context = CreateContextWrapper(pDevice1, pContext1);
	if (context == nullptr)
		return nullptr;

	// A deferred context must keep its D3D11Device alive independently.
	// The immediate context is owned by D3D11Device, so it must not acquire another device reference here.
	if (type == D3D11_DEVICE_CONTEXT_DEFERRED)
		pDevice->AddRef();

	// Establish the relationship before binding resources.
	// Binding can access the owning D3D11Device through the context.
	context->SetD3D11Device(pDevice);
	context->Bind3DMigotoResources();

	if (immediate && !G->runtime.constants_run)
		context->InitIniParams();

	COM_LOG_INFO("[D3D11Context][CREATE]: this=%p@%p type=%s device=%p",
		context, pContext1, type == D3D11_DEVICE_CONTEXT_IMMEDIATE ? "immediate" : "deferred", pDevice);

	return context;
}

xxmi::d3d11::D3D11Context::D3D11Context(ID3D11Device1 *pDevice1, ID3D11DeviceContext1 *pContext1) :
	mTracker(pContext1, pDevice1)
{
	mOrigDevice1 = pDevice1;
	_orig = pContext1;
	mDevice = nullptr;

	memset(mCurrentVertexBuffers, 0, sizeof(mCurrentVertexBuffers));
	mCurrentIndexBuffer = 0;
	memset(mCurrentVertexBuffersBindings, 0, sizeof(mCurrentVertexBuffersBindings));
	memset(&mCurrentIndexBufferBinding, 0, sizeof(mCurrentIndexBufferBinding));
	mCurrentVertexShader = 0;
	mCurrentVertexShaderHandle = nullptr;
	mCurrentPixelShader = 0;
	mCurrentPixelShaderHandle = nullptr;
	mCurrentComputeShader = 0;
	mCurrentComputeShaderHandle = nullptr;
	mCurrentGeometryShader = 0;
	mCurrentGeometryShaderHandle = nullptr;
	mCurrentDomainShader = 0;
	mCurrentDomainShaderHandle = nullptr;
	mCurrentHullShader = 0;
	mCurrentHullShaderHandle = nullptr;
	mCurrentDepthTarget = nullptr;
	mCurrentPSUAVStartSlot = 0;
	mCurrentPSNumUAVs = 0;
	mCurrentInputLayout = nullptr;
	mOriginalInputLayout = nullptr;
	mOverrideInputLayout = nullptr;
	mInputLayoutOverridden = false;
	mDeferred = pContext1->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED;

	// Initialize DHash only for immediate contexts.
	// Synchronous GPU readback is not supported on deferred contexts.
	if (pContext1->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
	{
		const HRESULT hr = mDHasher.Initialize(pDevice1);

		if (FAILED(hr))
			LogOverlayW(LOG_WARNING, L"Failed to initialize DHash64Gpu: %ls\n", DescribeHresult(hr).c_str());
	}
}

void xxmi::d3d11::D3D11Context::ResetTrackedShaderState()
{
	// The native context has just dropped everything it tracked;
	// mirror that in the wrapper so BeforeDraw does not dispatch overrides for shaders that are no longer bound.
	// The shader hashes are not refs, so they only need clearing;
	// the layout wrapper is refcounted and must be released the same way IASetInputLayout does it.
	mCurrentVertexShader = 0;
	mCurrentVertexShaderHandle = nullptr;
	mCurrentPixelShader = 0;
	mCurrentPixelShaderHandle = nullptr;
	mCurrentComputeShader = 0;
	mCurrentComputeShaderHandle = nullptr;
	mCurrentGeometryShader = 0;
	mCurrentGeometryShaderHandle = nullptr;
	mCurrentDomainShader = 0;
	mCurrentDomainShaderHandle = nullptr;
	mCurrentHullShader = 0;
	mCurrentHullShaderHandle = nullptr;

	// Generation 0 never matches, so the next draw resolves them for hash 0:
	mVertexShaderOverride = BoundShaderOverride();
	mHullShaderOverride = BoundShaderOverride();
	mDomainShaderOverride = BoundShaderOverride();
	mGeometryShaderOverride = BoundShaderOverride();
	mPixelShaderOverride = BoundShaderOverride();
	mComputeShaderOverride = BoundShaderOverride();

	if (mCurrentInputLayout) {
		mCurrentInputLayout->Release();
		mCurrentInputLayout = nullptr;
	}
}

xxmi::d3d11::D3D11Context::~D3D11Context()
{
	// Released here and not with the members: a deferred context lets go of its device below.
	mGameBindings.Clear();
	mReadbackRings.DropAll();

	mReadbackBuffers.for_each([](UINT, ID3D11Buffer* buffer)
	{
		if (buffer)
			buffer->Release();
	});

	if (_orig->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED)
		mDevice->Release();
}

// Save the corresponding D3D11Device, as we need to use it periodically to get access to the StereoParams.

void xxmi::d3d11::D3D11Context::SetD3D11Device(xxmi::d3d11::D3D11Device *pDevice)
{
	mDevice = pDevice;
}

xxmi::d3d11::D3D11Device* xxmi::d3d11::D3D11Context::GetD3D11Device()
{
	return mDevice;
}

// Use this one when you specifically don't want calls through this object to
// ever go back into 3DMigoto. If hooking is disabled this is identical to the
// above, but when hooking this will be the trampoline object instead:
ID3D11DeviceContext1* xxmi::d3d11::D3D11Context::GetPassThroughOrigContext1(void)
{
	return _orig;
}

// -----------------------------------------------------------------------------------------------

ULONG STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::AddRef(void)
{
	ID3D11DeviceContext1* const orig = _orig;

	// The immediate context is owned by D3D11Device.
	// External references share the device's reference count.
	if (orig->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
	{
		xxmi::d3d11::D3D11Device* const device = mDevice;
		const ULONG ref_device = device->AddRef();
		const ULONG ref = ref_device > 0 ? ref_device - 1 : 0;
		//LogDebug("[D3D11Context]: AddRef(%p) -> ref=%lu ref_device=%lu (type=immediate device=%p this=%p@%p)", this, ref, ref_device, device, this, orig);
		return ref;
	}

	// Deferred contexts have an independent wrapper reference count.
	// The native reference is also incremented to keep the underlying
	// context alive for this wrapper reference.
	const ULONG ref_orig = orig->AddRef();
	const ULONG ref = static_cast<ULONG>(InterlockedIncrement(&_ref));
	//LogDebug("[D3D11Context]: AddRef(%p) -> ref=%lu ref_orig=%lu (type=deferred this=%p@%p)", this, ref, ref_orig, this, orig);
	return ref;
}

STDMETHODIMP_(ULONG) xxmi::d3d11::D3D11Context::Release(THIS)
{
	const void* const wrapper = this;
	ID3D11DeviceContext1* const orig = _orig;

	// Immediate context references are delegated to D3D11Device.
	if (orig->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
	{
		xxmi::d3d11::D3D11Device* const device = mDevice;
		// Release may destroy this context wrapper, so save values first.
		const ULONG device_ref = device->Release();
		const ULONG ref = device_ref > 0 ? device_ref - 1 : 0;
		//LogDebug("[D3D11Context]: Release(%p) -> ref=%lu device_ref=%lu (type=immediate device=%p this=%p@%p)\n", wrapper, ref, device_ref, device, wrapper, orig);
		return ref;
	}

	// Release one wrapper reference.
	const LONG ref = InterlockedDecrement(&_ref);

	if (ref != 0)
	{
		const ULONG ref_orig = orig->Release();
		//LogDebug("[D3D11Context]: Release(%p) -> ref=%ld ref_orig=%lu (type=deferred this=%p@%p)\n", wrapper, ref, ref_orig, wrapper, orig);
		return static_cast<ULONG>(ref);
	}

	const xxmi::d3d11::D3D11Device* const device = mDevice;

	// The destructor releases the deferred context's device reference.
	delete this;

	const ULONG ref_orig = orig->Release();

	COM_LOG_INFO("[D3D11Context][DESTROY]: ref=0 ref_orig=%lu (type=deferred device=%p this=%p@%p)", ref_orig, device, wrapper, orig);

	return 0;
}

// Releases the one native immediate-context reference owned by D3D11Device.
// This must not call D3D11Device::Release again, since the device is already in its final-release path.
void xxmi::d3d11::D3D11Context::ReleaseDeviceReference()
{
	const void* const wrapper = this;
	ID3D11DeviceContext1* const orig = _orig;
	const xxmi::d3d11::D3D11Device* const device = mDevice;

	mDevice = nullptr;

	// The wrapper destructor still needs the native context to be alive.
	delete this;

	const ULONG ref_orig = orig->Release();

	COM_LOG_INFO("[D3D11Context][DESTROY]: ref=0 ref_orig=%lu (type=immediate device=%p this=%p@%p)", ref_orig, device, wrapper, orig);
}

bool xxmi::d3d11::D3D11Context::check_and_upgrade_interface(REFIID riid)
{
	if (riid == __uuidof(this) ||
		riid == __uuidof(IUnknown) ||
		riid == __uuidof(ID3D11DeviceChild))
		return true;

	static constexpr IID iid_lookup[] = {
		__uuidof(ID3D11DeviceContext),  // {C0BFA96C-E089-44FB-8EAF-26F8796190DA}
		__uuidof(ID3D11DeviceContext1), // {BB2C6FAA-B5FB-4082-8E6B-388B8CFA90E1}
		__uuidof(ID3D11DeviceContext2), // {420D5B32-B90C-4DA4-BEF0-359F6A24A83A}
		__uuidof(ID3D11DeviceContext3), // {B4E3C01D-E79E-4637-91B2-510E9F4C9B8F}
		__uuidof(ID3D11DeviceContext4), // {917600DA-F58C-4C33-98D8-3E15B390FA24}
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
			const ID3D11DeviceContext1* const previous = _orig;
			const unsigned short previous_version = _interface_version;

			_orig->Release();
			_orig = static_cast<ID3D11DeviceContext1*>(new_interface);
			_interface_version = version;

			COM_LOG_INFO("[D3D11Context][INTERFACE_UPGRADE]: ID3D11DeviceContext%hu -> ID3D11DeviceContext%hu (wrapper=%p original_before=%p original_after=%p)",
				static_cast<unsigned int>(previous_version), static_cast<unsigned int>(_interface_version), this, previous, _orig);
		}

		return true;
	}

	return false;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::QueryInterface(
	/* [in] */ REFIID riid,
	/* [iid_is][out] */ _COM_Outptr_ void __RPC_FAR *__RPC_FAR * ppvObj)
{
	if (!ppvObj)
	{
		LogDebug("[D3D11Context]: QueryInterface(%s) -> NULL_OUTPUT_POINTER (hr=0x%08X via=error this=%p@%p)\n",
			NameFromIID(riid).c_str(), static_cast<unsigned int>(E_POINTER), this, _orig);
		return E_POINTER;
	}

	*ppvObj = nullptr;

	if (check_and_upgrade_interface(riid))
	{
		AddRef();
		*ppvObj = this;
		LogDebug("[D3D11Context]: QueryInterface(%s) -> %p (hr=0x%08X via=wrapper this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// Interface ID to query the original object from a proxy object
	if (riid == IID_UnwrappedObject)
	{
		_orig->AddRef();
		*ppvObj = _orig;
		LogDebug("[D3D11Context]: QueryInterface(%s) -> %p (hr=0x%08X via=unwrapped_original this=%p@%p)\n",
			NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(S_OK), this, _orig);
		return S_OK;
	}

	// The upgrade above failed, so the original does not support these either:
	if (riid == __uuidof(ID3D11DeviceContext2) ||
		riid == __uuidof(ID3D11DeviceContext3) ||
		riid == __uuidof(ID3D11DeviceContext4))
	{
		LogDebug("[D3D11Context]: QueryInterface(%s) -> NOT_SUPPORTED (hr=0x%08X via=blocked this=%p@%p)\n",
			NameFromIID(riid).c_str(), static_cast<unsigned int>(E_NOINTERFACE), this, _orig);
		return E_NOINTERFACE;
	}

	// Unimplemented interfaces:
	//   ID3D11VideoContext  {61F21C45-3C0E-4a74-9CEA-67100D9AD5E4}
	//   ID3D11VideoContext1 {A7F026DA-A5F8-4487-A564-15E34357651E}
	//   ID3D11VideoContext2 {C4E7374C-6243-4D1B-AE87-52B4F740E261}
	//   ID3D11VideoContext3 {A9E2FAA0-CB39-418F-A0B7-D8AAD4DE672E}

	const HRESULT hr = _orig->QueryInterface(riid, ppvObj);
	LogDebug("[D3D11Context]: QueryInterface(%s) -> %p (hr=0x%08X via=original this=%p@%p)\n",
		NameFromIID(riid).c_str(), *ppvObj, static_cast<unsigned int>(hr), this, _orig);

	return hr;
}

// -----------------------------------------------------------------------------------------------

// ******************* ID3D11DeviceChild interface

// Returns our subclassed version of the Device.
// But the method signature cannot be altered.
// Since we can't alter what the object has stored, this returns just
// the superclass call.  If the object was created correctly, that should
// be a D3D11Device object.
// The previous version of this call would fetch the D3D11Device from a list,
// and thus this new approach may be broken.

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GetDevice(THIS_
	/* [annotation] */
	__out  ID3D11Device **ppDevice)
{
	if (ppDevice == nullptr)
		return;

	LogDebug("D3D11Context::GetDevice(%s@%p) returns %p\n", type_name(this), this, mDevice);

	if (mDevice != nullptr)
	{
		mDevice->AddRef();
		*ppDevice = mDevice;
		return;
	}

	_orig->GetDevice(ppDevice);
}

STDMETHODIMP xxmi::d3d11::D3D11Context::GetPrivateData(THIS_
	/* [annotation] */
	__in  REFGUID guid,
	/* [annotation] */
	__inout  UINT *pDataSize,
	/* [annotation] */
	__out_bcount_opt(*pDataSize)  void *pData)
{
	LogDebug("D3D11Context::GetPrivateData(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(guid).c_str());

	const HRESULT hr = _orig->GetPrivateData(guid, pDataSize, pData);
	LogDebug("  returns result = %x, DataSize = %d\n", hr, *pDataSize);

	return hr;
}

STDMETHODIMP xxmi::d3d11::D3D11Context::SetPrivateData(THIS_
	/* [annotation] */
	__in  REFGUID guid,
	/* [annotation] */
	__in  UINT DataSize,
	/* [annotation] */
	__in_bcount_opt(DataSize)  const void *pData)
{
	LogInfo("D3D11Context::SetPrivateData(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(guid).c_str());
	LogInfo("  DataSize = %d\n", DataSize);

	const HRESULT hr = _orig->SetPrivateData(guid, DataSize, pData);
	LogInfo("  returns result = %x\n", hr);

	return hr;
}

STDMETHODIMP xxmi::d3d11::D3D11Context::SetPrivateDataInterface(THIS_
	/* [annotation] */
	__in  REFGUID guid,
	/* [annotation] */
	__in_opt  const IUnknown *pData)
{
	LogInfo("D3D11Context::SetPrivateDataInterface(%s@%p) called with IID: %s\n", type_name(this), this, NameFromIID(guid).c_str());

	const HRESULT hr = _orig->SetPrivateDataInterface(guid, pData);
	LogInfo("  returns result = %x\n", hr);

	return hr;
}

// -----------------------------------------------------------------------------------------------

void xxmi::d3d11::D3D11Context::RecordGameConstantBuffers(const Stage stage, const UINT StartSlot, const UINT NumBuffers,
		ID3D11Buffer *const *ppConstantBuffers, const UINT *pFirstConstant, const UINT *pNumConstants)
{
	if (G->resources.track_game_bindings)
		mGameBindings.SetConstantBuffers(stage, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}

// ******************* ID3D11DeviceContext interface

// These first routines all the boilerplate ones that just pass through to the original context.
// They need to be here in order to pass along the calls, since there is no proper object where
// it would normally go to the superclass. 

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers) ID3D11Buffer *const *ppConstantBuffers)
{
	_orig->VSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::VS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::VS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers) ID3D11Buffer *const *ppConstantBuffers)
{
	 _orig->PSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::PS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::PS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers) ID3D11Buffer *const *ppConstantBuffers)
{
	 _orig->GSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::GS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::GS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IASetPrimitiveTopology(THIS_
	/* [annotation] */
	__in D3D11_PRIMITIVE_TOPOLOGY Topology)
{
	 _orig->IASetPrimitiveTopology(Topology);
	mTracker.RecordTopology(Topology);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers) ID3D11SamplerState *const *ppSamplers)
{
	 _orig->VSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::VS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers) ID3D11SamplerState *const *ppSamplers)
{
	_orig->PSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::PS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::Begin(THIS_
	/* [annotation] */
	__in  ID3D11Asynchronous *pAsync)
{
	_orig->Begin(pAsync);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::End(THIS_
	/* [annotation] */
	__in  ID3D11Asynchronous *pAsync)
{
	 _orig->End(pAsync);
}

STDMETHODIMP xxmi::d3d11::D3D11Context::GetData(THIS_
	/* [annotation] */
	__in  ID3D11Asynchronous *pAsync,
	/* [annotation] */
	__out_bcount_opt(DataSize)  void *pData,
	/* [annotation] */
	__in  UINT DataSize,
	/* [annotation] */
	__in  UINT GetDataFlags)
{
	return _orig->GetData(pAsync, pData, DataSize, GetDataFlags);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::SetPredication(THIS_
	/* [annotation] */
	__in_opt ID3D11Predicate *pPredicate,
	/* [annotation] */
	__in  BOOL PredicateValue)
{
	return _orig->SetPredication(pPredicate, PredicateValue);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers) ID3D11SamplerState *const *ppSamplers)
{
	 _orig->GSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::GS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMSetBlendState(THIS_
	/* [annotation] */
	__in_opt  ID3D11BlendState *pBlendState,
	/* [annotation] */
	__in_opt  const FLOAT BlendFactor[4],
	/* [annotation] */
	__in  UINT SampleMask)
{
	 _orig->OMSetBlendState(pBlendState, BlendFactor, SampleMask);
	mTracker.RecordBlendState(pBlendState, BlendFactor, SampleMask);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMSetDepthStencilState(THIS_
	/* [annotation] */
	__in_opt  ID3D11DepthStencilState *pDepthStencilState,
	/* [annotation] */
	__in  UINT StencilRef)
{
	 _orig->OMSetDepthStencilState(pDepthStencilState, StencilRef);
	mTracker.RecordDepthStencilState(pDepthStencilState, StencilRef);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::SOSetTargets(THIS_
	/* [annotation] */
	__in_range(0, D3D11_SO_BUFFER_SLOT_COUNT)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount_opt(NumBuffers)  ID3D11Buffer *const *ppSOTargets,
	/* [annotation] */
	__in_ecount_opt(NumBuffers)  const UINT *pOffsets)
{
	 _orig->SOSetTargets(NumBuffers, ppSOTargets, pOffsets);
	mTracker.RecordStreamOutputTargets(NumBuffers, ppSOTargets);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSSetState(THIS_
	/* [annotation] */
	__in_opt  ID3D11RasterizerState *pRasterizerState)
{
	 _orig->RSSetState(pRasterizerState);
	mTracker.RecordRasterizerState(pRasterizerState);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSSetViewports(THIS_
	/* [annotation] */
	__in_range(0, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)  UINT NumViewports,
	/* [annotation] */
	__in_ecount_opt(NumViewports)  const D3D11_VIEWPORT *pViewports)
{
	 _orig->RSSetViewports(NumViewports, pViewports);
	mTracker.RecordViewports(NumViewports, pViewports);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSSetScissorRects(THIS_
	/* [annotation] */
	__in_range(0, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)  UINT NumRects,
	/* [annotation] */
	__in_ecount_opt(NumRects)  const D3D11_RECT *pRects)
{
	 _orig->RSSetScissorRects(NumRects, pRects);
	mTracker.RecordScissorRects(NumRects, pRects);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CopyStructureCount(THIS_
	/* [annotation] */
	__in  ID3D11Buffer *pDstBuffer,
	/* [annotation] */
	__in  UINT DstAlignedByteOffset,
	/* [annotation] */
	__in  ID3D11UnorderedAccessView *pSrcView)
{
	 _orig->CopyStructureCount(pDstBuffer, DstAlignedByteOffset, pSrcView);

	InvalidateResourceWrites(pDstBuffer);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::SetResourceMinLOD(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pResource,
	FLOAT MinLOD)
{
	 _orig->SetResourceMinLOD(pResource, MinLOD);
}

STDMETHODIMP_(FLOAT) xxmi::d3d11::D3D11Context::GetResourceMinLOD(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pResource)
{
	const FLOAT ret = _orig->GetResourceMinLOD(pResource);

	return ret;
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ExecuteCommandList(THIS_
	/* [annotation] */
	__in  ID3D11CommandList *pCommandList,
	BOOL RestoreContextState)
{
	// Only a call that reached D3D can have reset its state:
	if (G->resources.deferred_contexts_enabled) {
		_orig->ExecuteCommandList(pCommandList, RestoreContextState);
		InvalidateCommandListWrites(pCommandList);

		if (!RestoreContextState) {
			mTracker.Reset();
			mGameBindings.Clear();
		}
	}

	if (!RestoreContextState) {
		// This is equivalent to calling ClearState() afterwards, so we
		// need to reset the tracked state and rebind the 3DMigoto resources now.
		// See also FinishCommandList's RestoreDeferredContextState:
		ResetTrackedShaderState();
		Bind3DMigotoResources();
	}
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers)  ID3D11SamplerState *const *ppSamplers)
{
	 _orig->HSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::HS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers)
{
	 _orig->HSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::HS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::HS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers)  ID3D11SamplerState *const *ppSamplers)
{
	 _orig->DSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::DS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers)
{
	 _orig->DSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::DS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::DS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSSetUnorderedAccessViews(THIS_
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - StartSlot)  UINT NumUAVs,
	/* [annotation] */
	__in_ecount(NumUAVs)  ID3D11UnorderedAccessView *const *ppUnorderedAccessViews,
	/* [annotation] */
	__in_ecount(NumUAVs)  const UINT *pUAVInitialCounts)
{
	if (ppUnorderedAccessViews) {
		// TODO: Record stats on unordered access view usage
		for (UINT i = 0; i < NumUAVs; ++i) {
			if (!ppUnorderedAccessViews[i])
				continue;
			// TODO: Record stats
		}
	}

	_orig->CSSetUnorderedAccessViews(StartSlot, NumUAVs, ppUnorderedAccessViews, pUAVInitialCounts);
	mTracker.RecordComputeUavs(StartSlot, NumUAVs, ppUnorderedAccessViews);
}


STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSSetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__in_ecount(NumSamplers)  ID3D11SamplerState *const *ppSamplers)
{
	 _orig->CSSetSamplers(StartSlot, NumSamplers, ppSamplers);
	mTracker.RecordSamplers(Stage::CS, StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSSetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers)
{
	 _orig->CSSetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
	mTracker.RecordConstantBuffers(Stage::CS, StartSlot, NumBuffers, ppConstantBuffers, nullptr, nullptr);
	RecordGameConstantBuffers(Stage::CS, StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->VSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->PSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11PixelShader **ppPixelShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->PSGetShader(ppPixelShader, ppClassInstances, pNumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->PSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11VertexShader **ppVertexShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->VSGetShader(ppVertexShader, ppClassInstances, pNumClassInstances);

	// Todo: At GetShader, we need to return the original shader if it's been reloaded.
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::PSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->PSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IAGetVertexBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount_opt(NumBuffers)  ID3D11Buffer **ppVertexBuffers,
	/* [annotation] */
	__out_ecount_opt(NumBuffers)  UINT *pStrides,
	/* [annotation] */
	__out_ecount_opt(NumBuffers)  UINT *pOffsets)
{
	 _orig->IAGetVertexBuffers(StartSlot, NumBuffers, ppVertexBuffers, pStrides, pOffsets);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IAGetIndexBuffer(THIS_
	/* [annotation] */
	__out_opt  ID3D11Buffer **pIndexBuffer,
	/* [annotation] */
	__out_opt  DXGI_FORMAT *Format,
	/* [annotation] */
	__out_opt  UINT *Offset)
{
	 _orig->IAGetIndexBuffer(pIndexBuffer, Format, Offset);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->GSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11GeometryShader **ppGeometryShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->GSGetShader(ppGeometryShader, ppClassInstances, pNumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IAGetPrimitiveTopology(THIS_
	/* [annotation] */
	__out  D3D11_PRIMITIVE_TOPOLOGY *pTopology)
{
	 _orig->IAGetPrimitiveTopology(pTopology);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->VSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::VSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->VSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GetPredication(THIS_
	/* [annotation] */
	__out_opt  ID3D11Predicate **ppPredicate,
	/* [annotation] */
	__out_opt  BOOL *pPredicateValue)
{
	 _orig->GetPredication(ppPredicate, pPredicateValue);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->GSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->GSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMGetRenderTargets(THIS_
	/* [annotation] */
	__in_range(0, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)  UINT NumViews,
	/* [annotation] */
	__out_ecount_opt(NumViews)  ID3D11RenderTargetView **ppRenderTargetViews,
	/* [annotation] */
	__out_opt  ID3D11DepthStencilView **ppDepthStencilView)
{
	 _orig->OMGetRenderTargets(NumViews, ppRenderTargetViews, ppDepthStencilView);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMGetRenderTargetsAndUnorderedAccessViews(THIS_
	/* [annotation] */
	__in_range(0, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)  UINT NumRTVs,
	/* [annotation] */
	__out_ecount_opt(NumRTVs)  ID3D11RenderTargetView **ppRenderTargetViews,
	/* [annotation] */
	__out_opt  ID3D11DepthStencilView **ppDepthStencilView,
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - 1)  UINT UAVStartSlot,
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - UAVStartSlot)  UINT NumUAVs,
	/* [annotation] */
	__out_ecount_opt(NumUAVs)  ID3D11UnorderedAccessView **ppUnorderedAccessViews)
{
	 _orig->OMGetRenderTargetsAndUnorderedAccessViews(NumRTVs, ppRenderTargetViews, ppDepthStencilView,
		UAVStartSlot, NumUAVs, ppUnorderedAccessViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMGetBlendState(THIS_
	/* [annotation] */
	__out_opt  ID3D11BlendState **ppBlendState,
	/* [annotation] */
	__out_opt  FLOAT BlendFactor[4],
	/* [annotation] */
	__out_opt  UINT *pSampleMask)
{
	 _orig->OMGetBlendState(ppBlendState, BlendFactor, pSampleMask);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMGetDepthStencilState(THIS_
	/* [annotation] */
	__out_opt  ID3D11DepthStencilState **ppDepthStencilState,
	/* [annotation] */
	__out_opt  UINT *pStencilRef)
{
	 _orig->OMGetDepthStencilState(ppDepthStencilState, pStencilRef);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::SOGetTargets(THIS_
	/* [annotation] */
	__in_range(0, D3D11_SO_BUFFER_SLOT_COUNT)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppSOTargets)
{
	 _orig->SOGetTargets(NumBuffers, ppSOTargets);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSGetState(THIS_
	/* [annotation] */
	__out  ID3D11RasterizerState **ppRasterizerState)
{
	 _orig->RSGetState(ppRasterizerState);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSGetViewports(THIS_
	/* [annotation] */
	__inout /*_range(0, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE )*/   UINT *pNumViewports,
	/* [annotation] */
	__out_ecount_opt(*pNumViewports)  D3D11_VIEWPORT *pViewports)
{
	 _orig->RSGetViewports(pNumViewports, pViewports);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::RSGetScissorRects(THIS_
	/* [annotation] */
	__inout /*_range(0, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE )*/   UINT *pNumRects,
	/* [annotation] */
	__out_ecount_opt(*pNumRects)  D3D11_RECT *pRects)
{
	 _orig->RSGetScissorRects(pNumRects, pRects);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->HSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11HullShader **ppHullShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->HSGetShader(ppHullShader, ppClassInstances, pNumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->HSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::HSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->HSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->DSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11DomainShader **ppDomainShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->DSGetShader(ppDomainShader, ppClassInstances, pNumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->DSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->DSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSGetShaderResources(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumViews,
	/* [annotation] */
	__out_ecount(NumViews)  ID3D11ShaderResourceView **ppShaderResourceViews)
{
	 _orig->CSGetShaderResources(StartSlot, NumViews, ppShaderResourceViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSGetUnorderedAccessViews(THIS_
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - StartSlot)  UINT NumUAVs,
	/* [annotation] */
	__out_ecount(NumUAVs)  ID3D11UnorderedAccessView **ppUnorderedAccessViews)
{
	 _orig->CSGetUnorderedAccessViews(StartSlot, NumUAVs, ppUnorderedAccessViews);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSGetShader(THIS_
	/* [annotation] */
	__out  ID3D11ComputeShader **ppComputeShader,
	/* [annotation] */
	__out_ecount_opt(*pNumClassInstances)  ID3D11ClassInstance **ppClassInstances,
	/* [annotation] */
	__inout_opt  UINT *pNumClassInstances)
{
	 _orig->CSGetShader(ppComputeShader, ppClassInstances, pNumClassInstances);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSGetSamplers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT - StartSlot)  UINT NumSamplers,
	/* [annotation] */
	__out_ecount(NumSamplers)  ID3D11SamplerState **ppSamplers)
{
	 _orig->CSGetSamplers(StartSlot, NumSamplers, ppSamplers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CSGetConstantBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__out_ecount(NumBuffers)  ID3D11Buffer **ppConstantBuffers)
{
	 _orig->CSGetConstantBuffers(StartSlot, NumBuffers, ppConstantBuffers);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ClearState(THIS)
{
	_orig->ClearState();
	mTracker.Reset();

	// ClearState() unbinds everything the wrapper tracks as well;
	// reset the tracked state so BeforeDraw/IAGetInputLayout do not report stale shaders or layouts,
	// then rebind our own resources.
	ResetTrackedShaderState();

	 // ClearState() will unbind StereoParams and IniParams, so we need to
	 // rebind them now:
	 Bind3DMigotoResources();
	 mGameBindings.Clear();
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::Flush(THIS)
{
	 _orig->Flush();
}

STDMETHODIMP_(D3D11_DEVICE_CONTEXT_TYPE) xxmi::d3d11::D3D11Context::GetType(THIS)
{
	return _orig->GetType();
}

STDMETHODIMP_(UINT) xxmi::d3d11::D3D11Context::GetContextFlags(THIS)
{
	return _orig->GetContextFlags();
}

STDMETHODIMP xxmi::d3d11::D3D11Context::FinishCommandList(THIS_
	BOOL RestoreDeferredContextState,
	/* [annotation] */
	__out_opt  ID3D11CommandList **ppCommandList)
{
	const BOOL ret = _orig->FinishCommandList(RestoreDeferredContextState, ppCommandList);

	AttachRecordedWrites(SUCCEEDED(ret) && ppCommandList ? *ppCommandList : nullptr);

	if (SUCCEEDED(ret))
		ResetCallCounters();

	if (!RestoreDeferredContextState)
		mTracker.Reset();

	if (!RestoreDeferredContextState) {
		// This is equivalent to calling ClearState() afterwards, so we
		// need to reset the tracked state and rebind the 3DMigoto resources now.
		// See also ExecuteCommandList's RestoreContextState:
		ResetTrackedShaderState();
		Bind3DMigotoResources();
	}

	// A reload that turns recording off cannot reach a context another thread records on, so it is emptied here.
	if (!RestoreDeferredContextState || !G->resources.track_game_bindings)
		mGameBindings.Clear();

	return ret;
}

// -----------------------------------------------------------------------------
// Sort of D3D11Context1
//
//	Requires Win7 Platform Update

// Hierarchy:
//  D3D11Context <- ID3D11DeviceContext1 <- ID3D11DeviceContext <- ID3D11DeviceChild <- IUnknown


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::DiscardView(
	/* [annotation] */
	_In_  ID3D11View *pResourceView)
{
	_orig->DiscardView(pResourceView);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::VSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->VSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::VS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::VS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::HSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->HSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::HS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::HS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::DSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->DSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::DS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::DS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::GSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->GSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::GS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::GS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::PSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->PSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::PS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::PS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::CSSetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  ID3D11Buffer *const *ppConstantBuffers,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pFirstConstant,
	/* [annotation] */
	_In_reads_opt_(NumBuffers)  const UINT *pNumConstants)
{
	_orig->CSSetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	mTracker.RecordConstantBuffers(Stage::CS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
	RecordGameConstantBuffers(Stage::CS, StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::VSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->VSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::HSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->HSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::DSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->DSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::GSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->GSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::PSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->PSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::CSGetConstantBuffers1(
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	_In_range_(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  ID3D11Buffer **ppConstantBuffers,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pFirstConstant,
	/* [annotation] */
	_Out_writes_opt_(NumBuffers)  UINT *pNumConstants)
{
	_orig->CSGetConstantBuffers1(StartSlot, NumBuffers, ppConstantBuffers, pFirstConstant, pNumConstants);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::SwapDeviceContextState(
	/* [annotation] */
	_In_  ID3DDeviceContextState *pState,
	/* [annotation] */
	_Out_opt_  ID3DDeviceContextState **ppPreviousState)
{
	_orig->SwapDeviceContextState(pState, ppPreviousState);
	mTracker.MarkAllUnknown();

	// Swapping the context state replaces the native context's tracked state;
	// the wrapper's tracked shaders/layout no longer describe what is bound,
	// so reset them too.
	// If a game or overlay creates separate context state objects we won't have had a chance to bind the 3DMigoto resources when it was first created,
	// so do so now:
	ResetTrackedShaderState();
	Bind3DMigotoResources();
	mGameBindings.Clear();
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::ClearView(
	/* [annotation] */
	_In_  ID3D11View *pView,
	/* [annotation] */
	_In_  const FLOAT Color[4],
	/* [annotation] */
	_In_reads_opt_(NumRects)  const D3D11_RECT *pRect,
	UINT NumRects)
{
	// TODO: Add a command list here, but we probably actualy want to call
	// the existing RTV / DSV / UAV clear command lists instead for
	// compatibility with engines that might use this if the feature level
	// is high enough, and the others if it is not.
	_orig->ClearView(pView, Color, pRect, NumRects);
	InvalidateViewWrites(pView);
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::DiscardView1(
	/* [annotation] */
	_In_  ID3D11View *pResourceView,
	/* [annotation] */
	_In_reads_opt_(NumRects)  const D3D11_RECT *pRects,
	UINT NumRects)
{
	_orig->DiscardView1(pResourceView, pRects, NumRects);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::ResizeTilePool(ID3D11Buffer *pTilePool, const UINT64 NewSizeInBytes)
{
	assert(_interface_version >= 2);
	return static_cast<ID3D11DeviceContext2*>(_orig)->ResizeTilePool(pTilePool, NewSizeInBytes);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::TiledResourceBarrier(ID3D11DeviceChild *pTiledResourceOrViewAccessBeforeBarrier, ID3D11DeviceChild *pTiledResourceOrViewAccessAfterBarrier)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->TiledResourceBarrier(pTiledResourceOrViewAccessBeforeBarrier, pTiledResourceOrViewAccessAfterBarrier);
}

BOOL STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::IsAnnotationEnabled()
{
	assert(_interface_version >= 2);
	return static_cast<ID3D11DeviceContext2*>(_orig)->IsAnnotationEnabled();
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::SetMarkerInt(const LPCWSTR pLabel, const INT Data)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->SetMarkerInt(pLabel, Data);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::BeginEventInt(const LPCWSTR pLabel, const INT Data)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->BeginEventInt(pLabel, Data);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::EndEvent()
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->EndEvent();
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::Flush1(const D3D11_CONTEXT_TYPE ContextType, const HANDLE hEvent)
{
	assert(_interface_version >= 3);
	static_cast<ID3D11DeviceContext3*>(_orig)->Flush1(ContextType, hEvent);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::SetHardwareProtectionState(const BOOL HwProtectionEnable)
{
	assert(_interface_version >= 3);
	static_cast<ID3D11DeviceContext3*>(_orig)->SetHardwareProtectionState(HwProtectionEnable);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::GetHardwareProtectionState(BOOL *pHwProtectionEnable)
{
	assert(_interface_version >= 3);
	static_cast<ID3D11DeviceContext3*>(_orig)->GetHardwareProtectionState(pHwProtectionEnable);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::Signal(ID3D11Fence *pFence, const UINT64 Value)
{
	assert(_interface_version >= 4);
	return static_cast<ID3D11DeviceContext4*>(_orig)->Signal(pFence, Value);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::Wait(ID3D11Fence *pFence, const UINT64 Value)
{
	assert(_interface_version >= 4);
	return static_cast<ID3D11DeviceContext4*>(_orig)->Wait(pFence, Value);
}
