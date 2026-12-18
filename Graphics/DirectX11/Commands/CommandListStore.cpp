// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/Hash.h"
#include "D3D11Operands.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>


void StoreCommand::run(xxmi::ExecutionContext &execution_context)
{
	CommandListState *state = EnterD3D11Command(execution_context, keeps_binds);

	xxmi::d3d11::D3D11Context* context = state->mContext;
	ID3D11DeviceContext* orig_context = state->mOrigContext1;

	ResourceCopyInfo src_info;
	ID3D11Resource* src_resource = src.GetResource(state, &src_info);
	if (src_info.view)
		src_info.view->Release();

	if (!src_resource)
	{
		LogInfo("StoreCommand: Failed to acquire source resource\n");
		return;
	}

	// The store parser accepts a general resource target, but readback here needs the buffer descriptor API.
	// A texture or non-buffer view resolved through GetResource must not be cast and queried as a buffer.
	D3D11_RESOURCE_DIMENSION src_dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
	src_resource->GetType(&src_dim);
	if (src_dim != D3D11_RESOURCE_DIMENSION_BUFFER) {
		LogInfo("StoreCommand: source resource is not a buffer (dimension %u)\n", (UINT)src_dim);
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	D3D11_BUFFER_DESC src_desc = {};
	static_cast<ID3D11Buffer*>(src_resource)->GetDesc(&src_desc);

	const UINT value_index = (UINT)offset_expression->evaluate(state);
	const UINT value_size = sizeof(float);

	// StoreCommand historically treats the source as a flat sequence of 4-byte values.
	// The requested offset is therefore a value index, regardless of whether the underlying buffer is structured.
	const UINT64 value_byte_offset = static_cast<UINT64>(value_index) * value_size;

	float value;

	// Prefer reading requested value from the CPU-side cache whenever it is available.
	if (TryReadValueFromCache(src_resource, value_byte_offset, value))
	{
		SetOutputValue(state, value);
		src_resource->Release();
		return;
	}

	UINT64 copy_offset = 0;
	UINT64 copy_size = 0;
	UINT value_offset = 0;

	// Calculate the GPU copy region required to retrieve the value.
	if (!CalculateCopyRegion(src_desc, value_size, value_byte_offset, &copy_offset, &copy_size, &value_offset))
	{
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	// Make sure the complete source copy region is inside the buffer.
	if (copy_offset > src_desc.ByteWidth || copy_size > src_desc.ByteWidth - copy_offset)
	{
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	// Fall back to GPU readback when the value is not available in the cache.
	if (ReadValueFromGPU(context, orig_context, src_resource, copy_offset, copy_size, value_offset, value))
	{
		SetOutputValue(state, value);
	}
	else
	{
		SetOutputValue(state, 0.0f);
	}

	src_resource->Release();
}

// Calculate the source copy region needed to retrieve a value from the buffer.
bool StoreCommand::CalculateCopyRegion(
	const D3D11_BUFFER_DESC& src_desc,
	const UINT value_size,
	UINT64 value_byte_offset,
	UINT64* copy_offset,
	UINT64* copy_size,
	UINT* value_offset)
{
	const bool is_structured = (src_desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED) != 0;

	if (!is_structured)
	{
		// Non-structured buffers have no structure-alignment restriction,
		// so only the requested 4-byte value needs to be copied.
		*copy_offset = value_byte_offset;
		*copy_size = value_size;
		*value_offset = 0;
		return true;
	}

	const UINT stride = src_desc.StructureByteStride;

	if (stride == 0)
		return false;

	// CopySubresourceRegion requires a structured-buffer copy region to contain complete structure elements.
	// Find the first structure touched by the requested value.
	const UINT64 first_struct_offset = (value_byte_offset / stride) * stride;

	// The requested value occupies [value_byte_offset, value_end_offset).
	const UINT64 value_end_offset = value_byte_offset + value_size;

	// Round the end of the requested value up to a structure boundary. This allows the requested 4-byte value to span multiple structures when StructureByteStride is smaller than value_size.
	const UINT64 copy_end_offset = ((value_end_offset + stride - 1) / stride) * stride;

	// Copy whole structures, potentially more than one, while retaining the requested value's byte offset within the copied staging data.
	*copy_offset = first_struct_offset;
	*copy_size = copy_end_offset - first_struct_offset;
	*value_offset = static_cast<UINT>(value_byte_offset - first_struct_offset);

	return true;
}

// Read a value from the source buffer through the CPU-readable staging buffer.
bool StoreCommand::ReadValueFromGPU(
	xxmi::d3d11::D3D11Context* context,
	ID3D11DeviceContext* orig_context,
	ID3D11Resource* src_resource,
	UINT64 copy_offset,
	UINT64 copy_size,
	UINT value_offset,
	float& value)
{
	D3D11_BOX box = {};
	box.left = static_cast<UINT>(copy_offset);
	box.right = static_cast<UINT>(copy_offset + copy_size);
	box.top = 0;
	box.bottom = 1;
	box.front = 0;
	box.back = 1;

	// Acquire a cached staging buffer. Buffers are pooled by size and reused across calls to avoid repeated CreateBuffer() overhead.
	//
	// The staging buffer is always a linear CPU-readable buffer. It does not need to be structured even when the source buffer is structured.
	//
	// Its size is the complete copy region, which may contain multiple structures when the requested value crosses a structure boundary.
	ID3D11Buffer* staging = context->GetReadbackBuffer(static_cast<UINT>(copy_size));

	if (!staging)
	{
		LogInfo("StoreCommand: Failed to acquire readback buffer\n");
		return false;
	}

	// Copy the required source region into the CPU-readable staging buffer.
	orig_context->CopySubresourceRegion(staging, 0, 0, 0, 0, src_resource, 0, &box);

	// Map the staging buffer so the requested value can be read by the CPU.
	D3D11_MAPPED_SUBRESOURCE map = {};

	HRESULT hr = orig_context->Map(staging, 0, D3D11_MAP_READ, 0, &map);

	if (FAILED(hr))
	{
		LogInfo("StoreCommand: Map(D3D11_MAP_READ) failed (hr=0x%08X)\n", hr);
		return false;
	}

	// The staging buffer starts at copy_offset in the source resource. value_offset points from the beginning of the staging buffer to the requested 4-byte value.
	const uint8_t* data = static_cast<const uint8_t*>(map.pData);

	// Read the value before Unmap(), since the mapped pointer becomes invalid after the staging resource is unmapped.
	memcpy(&value, data + value_offset, sizeof(float));

	orig_context->Unmap(staging, 0);

	return true;
}

// Try to read the requested value directly from the CPU-side resource cache.
// Returns false when the resource has no cached snapshot or the requested range is not fully covered by it.
bool StoreCommand::TryReadValueFromCache(ID3D11Resource* resource, UINT64 byte_offset, float& value)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	ResourceHandleInfo* handle_info = GetResourceHandleInfo(resource);

	if (!handle_info ||
		!handle_info->cached_data ||
		byte_offset > handle_info->cached_data_size ||
		sizeof(float) > handle_info->cached_data_size - byte_offset)
	{
		return false;
	}

	const uint8_t* cached_data = handle_info->GetCachedData();
	memcpy(&value, cached_data + byte_offset, sizeof(float));

	return true;
}

void StoreCommand::SetOutputValue(CommandListState* state, float value)
{
	CommandListVariable* dst_var = var ? var : pool_var.GetPoolVariable(state, true);
	dst_var->fval = value;
}
