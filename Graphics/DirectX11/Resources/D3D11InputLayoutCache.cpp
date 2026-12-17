#include "../../../Platform/Windows/Os/lock.h"

#include "../D3D11Device.h"
#include "D3D11InputLayout.h"

xxmi::d3d11::D3D11InputLayout* xxmi::d3d11::D3D11Device::FindCachedInputLayout(uint64_t hash)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	auto it = mInputLayoutCache.find(hash);

	if (it == mInputLayoutCache.end()) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return nullptr;
	}

	xxmi::d3d11::D3D11InputLayout* layout = it->second;
	layout->AddRef();

	LeaveCriticalSection(&G->locks.mCriticalSection);

	return layout;
}

void xxmi::d3d11::D3D11Device::CacheInputLayout(uint64_t hash, D3D11InputLayout* layout)
{
	if (!layout)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	auto result = mInputLayoutCache.emplace(hash, layout);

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

HRESULT xxmi::d3d11::D3D11Device::CreateInputLayoutInternal(const D3D11_INPUT_ELEMENT_DESC* pInputElementDescs, UINT NumElements, const void* pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, uint64_t hash, D3D11InputLayout** ppLayout)
{
	if (!ppLayout)
		return E_INVALIDARG;

	*ppLayout = nullptr;

	ID3D11InputLayout* orig = nullptr;
	HRESULT hr = _orig->CreateInputLayout(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, &orig);

	if (FAILED(hr))
	{
		LogDebug("  Native CreateInputLayout failed: result=%x orig=%p\n", hr, orig);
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

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateCustomInputLayout(const D3D11_INPUT_ELEMENT_DESC *pInputElementDescs, UINT NumElements, const void *pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, ID3D11InputLayout **ppInputLayout)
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
	HRESULT hr = CreateInputLayoutInternal(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, hash, &layout);

	if (FAILED(hr))
		return hr;

	CacheInputLayout(hash, layout);
	*ppInputLayout = layout;

	LogDebug("  New custom layout handle=%p hash=%016llx\n", layout, hash);
	return S_OK;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC *pInputElementDescs, UINT NumElements, const void *pShaderBytecodeWithInputSignature, SIZE_T BytecodeLength, ID3D11InputLayout **ppInputLayout)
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
	HRESULT hr = CreateInputLayoutInternal(pInputElementDescs, NumElements, pShaderBytecodeWithInputSignature, BytecodeLength, 0, &layout);

	if (SUCCEEDED(hr))
		*ppInputLayout = layout;

	return hr;
}
