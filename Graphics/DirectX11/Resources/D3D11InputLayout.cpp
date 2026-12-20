#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/Resources/D3D11InputLayout.h"
#include "Platform/Windows/Os/System.h"
#include <algorithm>
#include "Core/Hash.h"
#include "Graphics/DirectX11/util.h"

xxmi::d3d11::D3D11InputLayout* xxmi::d3d11::D3D11Device::FindCachedInputLayout(const uint64_t hash)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	const auto it = mInputLayoutCache.find(hash);

	if (it == mInputLayoutCache.end()) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return nullptr;
	}

	xxmi::d3d11::D3D11InputLayout* layout = it->second;
	layout->AddRef();

	LeaveCriticalSection(&G->locks.mCriticalSection);

	return layout;
}

void xxmi::d3d11::D3D11Device::CacheInputLayout(const uint64_t hash, D3D11InputLayout* layout)
{
	if (!layout)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	const auto result = mInputLayoutCache.emplace(hash, layout);

	if (result.second)
		layout->AddRef();

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Device::ClearInputLayoutCache()
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	auto cache = std::move(mInputLayoutCache);

	LeaveCriticalSection(&G->locks.mCriticalSection);

	for (auto& entry : cache)
	{
		if (entry.second)
			entry.second->Release();
	}
}

HRESULT xxmi::d3d11::D3D11Device::CreateInputLayoutInternal(const D3D11_INPUT_ELEMENT_DESC* pInputElementDescs, const UINT NumElements, const void* pShaderBytecodeWithInputSignature, const SIZE_T BytecodeLength, const uint64_t hash, D3D11InputLayout** ppLayout)
{
	if (!ppLayout)
		return E_INVALIDARG;

	*ppLayout = nullptr;

	ID3D11InputLayout* orig = nullptr;
	const HRESULT hr = _orig->CreateInputLayout(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, &orig);

	if (FAILED(hr))
	{
		LogDebug("  Native CreateInputLayout failed: result=%S orig=%p\n", DescribeHresult(hr).c_str(), orig);

		return hr;
	}

	if (SUCCEEDED(hr) && !orig)
	{
		LogDebug("  Native CreateInputLayout returned success with null layout\n");

		return E_FAIL;
	}

	try
	{
		auto* layout = new xxmi::d3d11::D3D11InputLayout(orig, pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, hash);

		orig = nullptr;
		*ppLayout = layout;

		LogDebug("  New input layout handle=%p hash=%016llx\n", layout, hash);

		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		LogDebug("  EXCEPTION: std::bad_alloc creating input layout (NumElements=%u BytecodeLength=%zu hash=%016llx orig=%p)\n",
			NumElements, BytecodeLength, hash, orig);
		orig->Release();

		return E_OUTOFMEMORY;
	}
	catch (const std::exception& e)
	{
		LogDebug("  EXCEPTION: %s creating input layout (NumElements=%u BytecodeLength=%zu hash=%016llx orig=%p)\n",
			e.what(), NumElements, BytecodeLength, hash, orig);
		orig->Release();

		return E_FAIL;
	}
	catch (...)
	{
		LogDebug("  EXCEPTION: unknown exception creating input layout (NumElements=%u BytecodeLength=%zu hash=%016llx orig=%p)\n",
			NumElements, BytecodeLength, hash, orig);
		orig->Release();

		return E_FAIL;
	}
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateCustomInputLayout(const D3D11_INPUT_ELEMENT_DESC *pInputElementDescs, const UINT NumElements, const void *pShaderBytecodeWithInputSignature, const SIZE_T BytecodeLength, ID3D11InputLayout **ppInputLayout)
{
	LogDebug("D3D11Device::CreateCustomInputLayout(%s@%p) called ppInputLayout=%p pShaderSignature=%p BytecodeLength=%zu\n",
		type_name(this), this, ppInputLayout, pShaderBytecodeWithInputSignature, BytecodeLength);

	if (!ppInputLayout)
		return E_INVALIDARG;

	*ppInputLayout = nullptr;

	const uint64_t hash = CalculateInputLayoutHash(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength);

	xxmi::d3d11::D3D11InputLayout* cached = FindCachedInputLayout(hash);

	if (cached)
	{
		*ppInputLayout = cached;
		LogDebug("  Cached custom layout handle=%p hash=%016llx\n", cached, hash);
		return S_OK;
	}

	xxmi::d3d11::D3D11InputLayout* layout = nullptr;
	const HRESULT hr = CreateInputLayoutInternal(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, hash, &layout);

	if (FAILED(hr))
		return hr;

	CacheInputLayout(hash, layout);
	*ppInputLayout = layout;

	LogDebug("  New custom layout handle=%p hash=%016llx\n", layout, hash);
	return S_OK;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC *pInputElementDescs, const UINT NumElements, const void *pShaderBytecodeWithInputSignature, const SIZE_T BytecodeLength, ID3D11InputLayout **ppInputLayout)
{
	LogDebug("D3D11Device::CreateInputLayout(%s@%p) called ppInputLayout=%p pShaderSignature=%p BytecodeLength=%zu\n",
		type_name(this), this, ppInputLayout, pShaderBytecodeWithInputSignature, BytecodeLength);

	if (!ppInputLayout)
	{
		// Preserve the native API's validation-only behavior.
		return _orig->CreateInputLayout(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, nullptr);
	}

	*ppInputLayout = nullptr;

	xxmi::d3d11::D3D11InputLayout* layout = nullptr;
	const HRESULT hr = CreateInputLayoutInternal(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, 0, &layout);

	if (SUCCEEDED(hr))
		*ppInputLayout = layout;

	return hr;
}

namespace xxmi::d3d11 {

uint64_t CalculateInputLayoutHash(const D3D11_INPUT_ELEMENT_DESC* pElements, UINT numElements, const void* shaderSignature, SIZE_T signatureSize)
{
	// D3D11_INPUT_ELEMENT_DESC and xxmi::InputElementDesc are binary-identical PODs
	// (same field order and types), so the cast is safe:
	return xxmi::CalculateInputLayoutHash(
		reinterpret_cast<const xxmi::InputElementDesc*>(pElements), numElements, shaderSignature, signatureSize);
}

D3D11InputLayout::D3D11InputLayout(
	ID3D11InputLayout* orig, const D3D11_INPUT_ELEMENT_DESC* pElements, UINT numElements, const void* shaderSignature, SIZE_T signatureSize, uint64_t hash
) : mOrigLayout(orig)
{
	mElements.resize(numElements);
	mSemanticNames.resize(numElements);

	for (UINT i = 0; i < numElements; ++i)
	{
		mElements[i] = pElements[i];

		if (pElements[i].SemanticName)
		{
			mSemanticNames[i] = pElements[i].SemanticName;
			std::transform(mSemanticNames[i].begin(), mSemanticNames[i].end(), mSemanticNames[i].begin(), ::toupper);
			mElements[i].SemanticName = mSemanticNames[i].c_str();
		}
		else
		{
			mElements[i].SemanticName = nullptr;
		}
	}

	mShaderSignature.resize(signatureSize);
	if (signatureSize)
		memcpy(mShaderSignature.data(), shaderSignature, signatureSize);

	mLayoutHash = hash ? hash : CalculateInputLayoutHash(pElements, numElements, shaderSignature, signatureSize);
}

D3D11InputLayout::~D3D11InputLayout()
{
}

ID3D11InputLayout* D3D11InputLayout::GetOrigInputLayout() const
{
	return mOrigLayout;
}

const void* D3D11InputLayout::GetShaderSignature() const
{
	return mShaderSignature.empty() ? nullptr : mShaderSignature.data();
}

SIZE_T D3D11InputLayout::GetShaderSignatureSize() const
{
	return static_cast<SIZE_T>(mShaderSignature.size());
}

UINT D3D11InputLayout::GetElementCount() const
{
	return static_cast<UINT>(mElements.size());
}

const D3D11_INPUT_ELEMENT_DESC* D3D11InputLayout::GetElements() const
{
	return mElements.data();
}

uint64_t D3D11InputLayout::GetLayoutHash() const
{
	return mLayoutHash;
}

#pragma region IUnknown
HRESULT STDMETHODCALLTYPE D3D11InputLayout::QueryInterface(REFIID riid, void** ppvObject)
{
	if (!ppvObject)
		return E_POINTER;

	*ppvObject = nullptr;

	if (riid == __uuidof(IUnknown))
	{
		*ppvObject = static_cast<IUnknown*>(static_cast<ID3D11InputLayout*>(this));
	}
	else if (riid == __uuidof(ID3D11DeviceChild))
	{
		*ppvObject = static_cast<ID3D11DeviceChild*>(this);
	}
	else if (riid == __uuidof(ID3D11InputLayout))
	{
		*ppvObject = static_cast<ID3D11InputLayout*>(this);
	}
	else
	{
		return E_NOINTERFACE;
	}

	AddRef();
	return S_OK;
}

ULONG STDMETHODCALLTYPE D3D11InputLayout::AddRef()
{
	return ++mRefCount;
}

ULONG STDMETHODCALLTYPE D3D11InputLayout::Release()
{
	const ULONG ref = --mRefCount;

	if (ref == 0)
	{
		if (mOrigLayout)
			mOrigLayout->Release();
		delete this;
	}

	return ref;
}
#pragma endregion IUnknown

#pragma region ID3D11DeviceChild
void STDMETHODCALLTYPE D3D11InputLayout::GetDevice(ID3D11Device** ppDevice)
{
	mOrigLayout->GetDevice(ppDevice);
}

HRESULT STDMETHODCALLTYPE D3D11InputLayout::GetPrivateData(REFGUID guid, UINT* pDataSize, void* pData)
{
	return mOrigLayout->GetPrivateData(guid, pDataSize, pData);
}

HRESULT STDMETHODCALLTYPE D3D11InputLayout::SetPrivateData(REFGUID guid, const UINT DataSize, const void* pData)
{
	return mOrigLayout->SetPrivateData(guid, DataSize, pData);
}

HRESULT STDMETHODCALLTYPE D3D11InputLayout::SetPrivateDataInterface(REFGUID guid, const IUnknown* pData)
{
	return mOrigLayout->SetPrivateDataInterface(guid, pData);
}
#pragma endregion ID3D11DeviceChild

} // namespace xxmi::d3d11
