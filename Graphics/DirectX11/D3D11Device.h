#pragma once

#include "Graphics/DirectX11/D3D11Objects.h"
#include <unordered_map>
#include <d3d11_4.h>
#include <INITGUID.h>
#include "dxgi_device.hpp"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/D3D11SwapChain.h"

// {83FFD841-A5C9-46F4-8109-BC259558FEF4}
DEFINE_GUID(IID_D3D11Device,
0x83ffd841, 0xa5c9, 0x46f4, 0x81, 0x9, 0xbc, 0x25, 0x95, 0x58, 0xfe, 0xf4);

struct ShaderSource;

namespace xxmi::d3d11 {

// Forward declaration to allow circular reference between D3D11Context and D3D11Device.
// We need this to allow each to reference the other as needed.

class D3D11SwapChain;

// XXMI COM wrapper for ID3D11Device up to ID3D11Device5.
// The original object is only known to support ID3D11Device1:
// QueryInterface hands out a newer interface after _interface_version was raised to it.

class DECLSPEC_UUID("83FFD841-A5C9-46F4-8109-BC259558FEF4") D3D11Device : public DXGIDevice, public ID3D11Device5
{
private:
	ID3D11Device1* _orig;
	ID3D11DeviceContext1 *mOrigContext1 = nullptr;
	LONG _ref = 1;

	D3D11Context *mContext;
	D3D11SwapChain *mSwapChain;
	std::unordered_map<uint64_t, D3D11InputLayout*> mInputLayoutCache;

	bool mRegistered = false;

	bool TryAddRef(ULONG* ref_after = nullptr, ULONG* orig_ref_after = nullptr);
	static D3D11Device* Lookup(IUnknown * device);
	HRESULT Initialize();
	HRESULT EnsureImmediateContext();
	void RecordZBufferView(ID3D11Resource *pResource, ID3D11ShaderResourceView *pSRView);

	template <typename Context>
	void GetImmediateContextAs(Context **ppImmediateContext);
	template <typename Context>
	HRESULT CreateDeferredContextAs(UINT ContextFlags, Context **ppDeferredContext);

	// Utility routines
	char *_ReplaceShaderFromShaderFixes(UINT64 hash, const wchar_t *shaderType, const void *pShaderBytecode,
		SIZE_T BytecodeLength, SIZE_T &pCodeSize, string &foundShaderModel, ShaderSource &source,
		wstring &headerLine, const char *overrideShaderModel);

	template <class ID3D11Shader,
		 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
				 __in const void *pShaderBytecode,
				 __in SIZE_T BytecodeLength,
				 __in_opt ID3D11ClassLinkage *pClassLinkage,
				 __out_opt ID3D11Shader **ppShader)
		 >
	HRESULT ReplaceShaderFromShaderFixes(UINT64 hash, const void *pShaderBytecode, SIZE_T BytecodeLength,
		ID3D11ClassLinkage *pClassLinkage, ID3D11Shader **ppShader, const wchar_t *shaderType);

	template <class ID3D11Shader,
		 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
				 __in const void *pShaderBytecode,
				 __in SIZE_T BytecodeLength,
				 __in_opt ID3D11ClassLinkage *pClassLinkage,
				 __out_opt ID3D11Shader **ppShader)
		 >
	HRESULT ProcessShaderNotFoundInShaderFixes(UINT64 hash, const void *pShaderBytecode, SIZE_T BytecodeLength,
			ID3D11ClassLinkage *pClassLinkage, ID3D11Shader **ppShader, const wchar_t *shaderType);

	bool NeedOriginalShader(UINT64 hash);

	template <class ID3D11Shader,
		 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
				 __in const void *pShaderBytecode,
				 __in SIZE_T BytecodeLength,
				 __in_opt ID3D11ClassLinkage *pClassLinkage,
				 __out_opt ID3D11Shader **ppShader)
			 >
	void KeepOriginalShader(UINT64 hash, const wchar_t *shaderType, ID3D11Shader *pShader,
		const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage);

	void CreatePinkHuntingResources();

	// Templates of nearly identical functions
	template <class ID3D11Shader,
		 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
				 __in const void *pShaderBytecode,
				 __in SIZE_T BytecodeLength,
				 __in_opt ID3D11ClassLinkage *pClassLinkage,
				 __out_opt ID3D11Shader **ppShader)
		 >
	STDMETHODIMP CreateShader(THIS_
		/* [annotation] */
		__in  const void *pShaderBytecode,
		/* [annotation] */
		__in  SIZE_T BytecodeLength,
		/* [annotation] */
		__in_opt  ID3D11ClassLinkage *pClassLinkage,
		/* [annotation] */
		__out_opt  ID3D11Shader **ppShader,
		const wchar_t *shaderType);

	D3D11InputLayout* FindCachedInputLayout(uint64_t hash);
	void CacheInputLayout(uint64_t hash, D3D11InputLayout* layout);
	void ClearInputLayoutCache();
	HRESULT CreateInputLayoutInternal(const D3D11_INPUT_ELEMENT_DESC* pInputElementDescs, UINT NumElements, const void* pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, uint64_t hash, D3D11InputLayout** ppLayout);

public:
	ID3D11ShaderResourceView *mZBufferResourceView;
	ID3D11Texture1D *mIniTexture;
	ID3D11ShaderResourceView *mIniResourceView;
	// Special pixel shader to mark a selection with hot pink, null when it could not be created:
	ID3D11PixelShader *mPinkingShader;

	// Returns an AddRef'd D3D11Device.
	// Creates and initializes one when the incoming object is not already associated with a live D3D11Device.
	static HRESULT CreateOrGet(IUnknown* device, D3D11Device** ppDevice, IDXGIAdapter* adapter, IDXGIDevice1* original_dxgi_device);

	D3D11Device(IDXGIAdapter* adapter, IDXGIDevice1* original_dxgi_device, ID3D11Device1* original);
	~D3D11Device();

	HRESULT CreateIniParamResources();
	void Create3DMigotoResources();
	void SetD3D11Context(D3D11Context *pContext);
	void SetSwapChain(D3D11SwapChain *pSwapChain);

	D3D11Context* GetD3D11Context();
	D3D11SwapChain* GetSwapChain();
	ID3D11Device1* GetPassThroughOrigDevice1();
	ID3D11DeviceContext1* GetPassThroughOrigContext1();

	HRESULT STDMETHODCALLTYPE CreateCustomInputLayout(const D3D11_INPUT_ELEMENT_DESC* pInputElementDescs, UINT NumElements, const void* pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, ID3D11InputLayout** ppInputLayout);

	#pragma region IUnknown
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override;
	ULONG STDMETHODCALLTYPE AddRef() override;
	ULONG STDMETHODCALLTYPE Release() override;
	#pragma endregion IUnknown

	#pragma region ID3D11Device
	HRESULT STDMETHODCALLTYPE CreateBuffer(const D3D11_BUFFER_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Buffer **ppBuffer) override;
	HRESULT STDMETHODCALLTYPE CreateTexture1D(const D3D11_TEXTURE1D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture1D **ppTexture1D) override;
	HRESULT STDMETHODCALLTYPE CreateTexture2D(const D3D11_TEXTURE2D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture2D **ppTexture2D) override;
	HRESULT STDMETHODCALLTYPE CreateTexture3D(const D3D11_TEXTURE3D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture3D **ppTexture3D) override;
	HRESULT STDMETHODCALLTYPE CreateShaderResourceView(ID3D11Resource *pResource, const D3D11_SHADER_RESOURCE_VIEW_DESC *pDesc, ID3D11ShaderResourceView **ppSRView) override;
	HRESULT STDMETHODCALLTYPE CreateUnorderedAccessView(ID3D11Resource *pResource, const D3D11_UNORDERED_ACCESS_VIEW_DESC *pDesc, ID3D11UnorderedAccessView **ppUAView) override;
	HRESULT STDMETHODCALLTYPE CreateRenderTargetView(ID3D11Resource *pResource, const D3D11_RENDER_TARGET_VIEW_DESC *pDesc, ID3D11RenderTargetView **ppRTView) override;
	HRESULT STDMETHODCALLTYPE CreateDepthStencilView(ID3D11Resource *pResource, const D3D11_DEPTH_STENCIL_VIEW_DESC *pDesc, ID3D11DepthStencilView **ppDepthStencilView) override;
	HRESULT STDMETHODCALLTYPE CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC *pInputElementDescs, UINT NumElements, const void *pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, ID3D11InputLayout **ppInputLayout) override;
	HRESULT STDMETHODCALLTYPE CreateVertexShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11VertexShader **ppVertexShader) override;
	HRESULT STDMETHODCALLTYPE CreateGeometryShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11GeometryShader **ppGeometryShader) override;
	HRESULT STDMETHODCALLTYPE CreateGeometryShaderWithStreamOutput(const void *pShaderBytecode, SIZE_T BytecodeLength, const D3D11_SO_DECLARATION_ENTRY *pSODeclaration, UINT NumEntries, const UINT *pBufferStrides, UINT NumStrides, UINT RasterizedStream, ID3D11ClassLinkage *pClassLinkage, ID3D11GeometryShader **ppGeometryShader) override;
	HRESULT STDMETHODCALLTYPE CreatePixelShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11PixelShader **ppPixelShader) override;
	HRESULT STDMETHODCALLTYPE CreateHullShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11HullShader **ppHullShader) override;
	HRESULT STDMETHODCALLTYPE CreateDomainShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11DomainShader **ppDomainShader) override;
	HRESULT STDMETHODCALLTYPE CreateComputeShader(const void *pShaderBytecode, SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11ComputeShader **ppComputeShader) override;
	HRESULT STDMETHODCALLTYPE CreateClassLinkage(ID3D11ClassLinkage **ppLinkage) override;
	HRESULT STDMETHODCALLTYPE CreateBlendState(const D3D11_BLEND_DESC *pBlendStateDesc, ID3D11BlendState **ppBlendState) override;
	HRESULT STDMETHODCALLTYPE CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC *pDepthStencilDesc, ID3D11DepthStencilState **ppDepthStencilState) override;
	HRESULT STDMETHODCALLTYPE CreateRasterizerState(const D3D11_RASTERIZER_DESC *pRasterizerDesc, ID3D11RasterizerState **ppRasterizerState) override;
	HRESULT STDMETHODCALLTYPE CreateSamplerState(const D3D11_SAMPLER_DESC *pSamplerDesc, ID3D11SamplerState **ppSamplerState) override;
	HRESULT STDMETHODCALLTYPE CreateQuery(const D3D11_QUERY_DESC *pQueryDesc, ID3D11Query **ppQuery) override;
	HRESULT STDMETHODCALLTYPE CreatePredicate(const D3D11_QUERY_DESC *pPredicateDesc, ID3D11Predicate **ppPredicate) override;
	HRESULT STDMETHODCALLTYPE CreateCounter(const D3D11_COUNTER_DESC *pCounterDesc, ID3D11Counter **ppCounter) override;
	HRESULT STDMETHODCALLTYPE CreateDeferredContext(UINT ContextFlags, ID3D11DeviceContext **ppDeferredContext) override;
	HRESULT STDMETHODCALLTYPE OpenSharedResource(HANDLE hResource, REFIID ReturnedInterface, void **ppResource) override;
	HRESULT STDMETHODCALLTYPE CheckFormatSupport(DXGI_FORMAT Format, UINT *pFormatSupport) override;
	HRESULT STDMETHODCALLTYPE CheckMultisampleQualityLevels(DXGI_FORMAT Format, UINT SampleCount, UINT *pNumQualityLevels) override;
	void STDMETHODCALLTYPE CheckCounterInfo(D3D11_COUNTER_INFO *pCounterInfo) override;
	HRESULT STDMETHODCALLTYPE CheckCounter(const D3D11_COUNTER_DESC *pDesc, D3D11_COUNTER_TYPE *pType, UINT *pActiveCounters, LPSTR szName, UINT *pNameLength, LPSTR szUnits, UINT *pUnitsLength, LPSTR szDescription, UINT *pDescriptionLength) override;
	HRESULT STDMETHODCALLTYPE CheckFeatureSupport(D3D11_FEATURE Feature, void *pFeatureSupportData, UINT FeatureSupportDataSize) override;
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, UINT *pDataSize, void *pData) override;
	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, UINT DataSize, const void *pData) override;
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID guid, const IUnknown *pData) override;
	D3D_FEATURE_LEVEL STDMETHODCALLTYPE GetFeatureLevel() override;
	UINT STDMETHODCALLTYPE GetCreationFlags() override;
	HRESULT STDMETHODCALLTYPE GetDeviceRemovedReason() override;
	void STDMETHODCALLTYPE GetImmediateContext(ID3D11DeviceContext **ppImmediateContext) override;
	HRESULT STDMETHODCALLTYPE SetExceptionMode(UINT RaiseFlags) override;
	UINT STDMETHODCALLTYPE GetExceptionMode() override;
	#pragma endregion ID3D11Device

	#pragma region ID3D11Device1
	void STDMETHODCALLTYPE GetImmediateContext1(ID3D11DeviceContext1 **ppImmediateContext) override;
	HRESULT STDMETHODCALLTYPE CreateDeferredContext1(UINT ContextFlags, ID3D11DeviceContext1 **ppDeferredContext) override;
	HRESULT STDMETHODCALLTYPE CreateBlendState1(const D3D11_BLEND_DESC1 *pBlendStateDesc, ID3D11BlendState1 **ppBlendState) override;
	HRESULT STDMETHODCALLTYPE CreateRasterizerState1(const D3D11_RASTERIZER_DESC1 *pRasterizerDesc, ID3D11RasterizerState1 **ppRasterizerState) override;
	HRESULT STDMETHODCALLTYPE CreateDeviceContextState(UINT Flags, const D3D_FEATURE_LEVEL *pFeatureLevels, UINT FeatureLevels, UINT SDKVersion, REFIID EmulatedInterface, D3D_FEATURE_LEVEL *pChosenFeatureLevel, ID3DDeviceContextState **ppContextState) override;
	HRESULT STDMETHODCALLTYPE OpenSharedResource1(HANDLE hResource, REFIID returnedInterface, void **ppResource) override;
	HRESULT STDMETHODCALLTYPE OpenSharedResourceByName(LPCWSTR lpName, DWORD dwDesiredAccess, REFIID returnedInterface, void **ppResource) override;
	#pragma endregion ID3D11Device1

	#pragma region ID3D11Device2
	void STDMETHODCALLTYPE GetImmediateContext2(ID3D11DeviceContext2 **ppImmediateContext) override;
	HRESULT STDMETHODCALLTYPE CreateDeferredContext2(UINT ContextFlags, ID3D11DeviceContext2 **ppDeferredContext) override;
	void STDMETHODCALLTYPE GetResourceTiling(ID3D11Resource *pTiledResource, UINT *pNumTilesForEntireResource, D3D11_PACKED_MIP_DESC *pPackedMipDesc, D3D11_TILE_SHAPE *pStandardTileShapeForNonPackedMips, UINT *pNumSubresourceTilings, UINT FirstSubresourceTilingToGet, D3D11_SUBRESOURCE_TILING *pSubresourceTilingsForNonPackedMips) override;
	HRESULT STDMETHODCALLTYPE CheckMultisampleQualityLevels1(DXGI_FORMAT Format, UINT SampleCount, UINT Flags, UINT *pNumQualityLevels) override;
	#pragma endregion ID3D11Device2

	#pragma region ID3D11Device3
	HRESULT STDMETHODCALLTYPE CreateTexture2D1(const D3D11_TEXTURE2D_DESC1 *pDesc1, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture2D1 **ppTexture2D) override;
	HRESULT STDMETHODCALLTYPE CreateTexture3D1(const D3D11_TEXTURE3D_DESC1 *pDesc1, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture3D1 **ppTexture3D) override;
	HRESULT STDMETHODCALLTYPE CreateRasterizerState2(const D3D11_RASTERIZER_DESC2 *pRasterizerDesc, ID3D11RasterizerState2 **ppRasterizerState) override;
	HRESULT STDMETHODCALLTYPE CreateShaderResourceView1(ID3D11Resource *pResource, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *pDesc1, ID3D11ShaderResourceView1 **ppSRView1) override;
	HRESULT STDMETHODCALLTYPE CreateUnorderedAccessView1(ID3D11Resource *pResource, const D3D11_UNORDERED_ACCESS_VIEW_DESC1 *pDesc1, ID3D11UnorderedAccessView1 **ppUAView1) override;
	HRESULT STDMETHODCALLTYPE CreateRenderTargetView1(ID3D11Resource *pResource, const D3D11_RENDER_TARGET_VIEW_DESC1 *pDesc1, ID3D11RenderTargetView1 **ppRTView1) override;
	HRESULT STDMETHODCALLTYPE CreateQuery1(const D3D11_QUERY_DESC1 *pQueryDesc1, ID3D11Query1 **ppQuery1) override;
	void STDMETHODCALLTYPE GetImmediateContext3(ID3D11DeviceContext3 **ppImmediateContext) override;
	HRESULT STDMETHODCALLTYPE CreateDeferredContext3(UINT ContextFlags, ID3D11DeviceContext3 **ppDeferredContext) override;
	void STDMETHODCALLTYPE WriteToSubresource(ID3D11Resource *pDstResource, UINT DstSubresource, const D3D11_BOX *pDstBox, const void *pSrcData, UINT SrcRowPitch, UINT SrcDepthPitch) override;
	void STDMETHODCALLTYPE ReadFromSubresource(void *pDstData, UINT DstRowPitch, UINT DstDepthPitch, ID3D11Resource *pSrcResource, UINT SrcSubresource, const D3D11_BOX *pSrcBox) override;
	#pragma endregion ID3D11Device3

	#pragma region ID3D11Device4
	HRESULT STDMETHODCALLTYPE RegisterDeviceRemovedEvent(HANDLE hEvent, DWORD *pdwCookie) override;
	void STDMETHODCALLTYPE UnregisterDeviceRemoved(DWORD dwCookie) override;
	#pragma endregion ID3D11Device4

	#pragma region ID3D11Device5
	HRESULT STDMETHODCALLTYPE OpenSharedFence(HANDLE hFence, REFIID ReturnedInterface, void **ppFence) override;
	HRESULT STDMETHODCALLTYPE CreateFence(UINT64 InitialValue, D3D11_FENCE_FLAG Flags, REFIID ReturnedInterface, void **ppFence) override;
	#pragma endregion ID3D11Device5

	unsigned short _interface_version = 1;

	bool check_and_upgrade_interface(REFIID riid);
};

}

namespace xxmi::d3d11 {

// The device whose Present is dispatching input and overrides.
// The Core listeners and override logic carry no device,
// so the DX11 code they call back into reads it from here.
// Scopes nest, and are per thread like the Present that opens them.
class DispatchDeviceScope {
public:
	explicit DispatchDeviceScope(D3D11Device *device) :
		previous(current)
	{
		current = device;
	}

	~DispatchDeviceScope()
	{
		current = previous;
	}

	DispatchDeviceScope(const DispatchDeviceScope &) = delete;
	DispatchDeviceScope &operator=(const DispatchDeviceScope &) = delete;

	static D3D11Device *Current()
	{
		return current;
	}

private:
	D3D11Device *previous;
	static inline thread_local D3D11Device *current = nullptr;
};

// Callers only run while a device is dispatching them;
// without one there is nothing to run on, so fail loudly instead of dereferencing null.
D3D11Device *RequireDispatchDevice(const char *caller);

}
