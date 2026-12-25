// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Resources/D3D11ReadbackRing.h"
#include "Graphics/DirectX11/util.h"

#include <cstring>

using xxmi::ReadbackPoll;
using xxmi::ReadbackRequest;

void D3D11ReadbackRing::UseContext(ID3D11Device *new_device, ID3D11DeviceContext *new_context)
{
	if (device == new_device && context == new_context)
		return;

	Drop();

	device = new_device;
	context = new_context;
}

HRESULT D3D11ReadbackRing::ReadSlot(const unsigned slot, const ReadbackRequest &request, std::vector<float> *values)
{
	D3D11_MAPPED_SUBRESOURCE map = {};

	const HRESULT hr = context->Map(buffers[slot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map);

	if (FAILED(hr))
		return hr;

	values->resize(request.value_count);
	memcpy(values->data(), static_cast<const uint8_t *>(map.pData) + request.value_offset, request.value_count * sizeof(float));

	context->Unmap(buffers[slot].Get(), 0);

	return S_OK;
}

HRESULT D3D11ReadbackRing::Poll(Readback *readback)
{
	HRESULT hr = S_FALSE;

	const ReadbackPoll result = ring.Poll([&](const unsigned slot, const ReadbackRequest &request) {
		hr = ReadSlot(slot, request, &readback->values);

		if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
			return ReadbackPoll::PENDING;
		if (FAILED(hr))
			return ReadbackPoll::FAILED;

		readback->request = request;
		return ReadbackPoll::READY;
	});

	return result == ReadbackPoll::PENDING ? S_FALSE : hr;
}

HRESULT D3D11ReadbackRing::ReserveBuffer(const unsigned slot, const UINT size)
{
	if (!ring.NeedsBuffer(slot, size))
		return S_OK;

	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = size;
	desc.Usage = D3D11_USAGE_STAGING;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

	LockResourceCreationMode();
	const HRESULT hr = device->CreateBuffer(&desc, nullptr, buffers[slot].ReleaseAndGetAddressOf());
	UnlockResourceCreationMode();

	if (SUCCEEDED(hr))
		ring.SetCapacity(slot, size);

	return hr;
}

HRESULT D3D11ReadbackRing::Copy(ID3D11Buffer *buffer, const UINT byte_offset, const UINT value_count, const float target_index)
{
	const std::optional<unsigned> slot = ring.FreeSlot();
	if (!slot)
		return S_FALSE;

	D3D11_BUFFER_DESC desc = {};
	buffer->GetDesc(&desc);

	const xxmi::CacheCopyRange copy = xxmi::widen_readback_range({ byte_offset, value_count * sizeof(float) }, desc.ByteWidth,
			desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED ? desc.StructureByteStride : 0,
			(desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) != 0);
	const UINT first = static_cast<UINT>(copy.offset);
	const UINT size = static_cast<UINT>(copy.size);

	const HRESULT hr = ReserveBuffer(*slot, size);
	if (FAILED(hr))
		return hr;

	// A whole copy takes no box: before feature level 11.1 a constant buffer cannot have one.
	const D3D11_BOX box = { first, 0, 0, first + size, 1, 1 };
	context->CopySubresourceRegion(buffers[*slot].Get(), 0, 0, 0, 0, buffer, 0, size == desc.ByteWidth ? nullptr : &box);

	ring.Push({ value_count, byte_offset - first, target_index });

	return S_OK;
}

void D3D11ReadbackRing::Drop()
{
	ring.Clear();

	for (auto &buffer : buffers)
		buffer.Reset();
}
