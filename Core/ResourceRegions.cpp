// Core/DrawRegionMath.cpp
#include "Core/ResourceRegions.h"

namespace xxmi {

uint32_t GetVertexBufferRegionOffset(const uint32_t stride, const DrawRegionInfo &call_info, const uint32_t byte_offset)
{
	const uint32_t byte_size = stride * call_info.FirstVertex;
	return byte_offset + byte_size;
}

uint32_t GetIndexBufferRegionOffset(const bool is_r32_uint, const DrawRegionInfo &call_info, const uint32_t byte_offset)
{
	const uint32_t index_stride = is_r32_uint ? 4 : 2;
	const uint32_t byte_size = index_stride * call_info.FirstIndex;
	return byte_offset + byte_size;
}

uint32_t GetVertexBufferRegionSize(const uint32_t stride, const DrawRegionInfo &call_info)
{
	// If VertexCount is not provided, estimate it from the index count:
	// 0.15 * x + 3
	const uint32_t vertex_count = call_info.VertexCount > 0 ? call_info.VertexCount : (3 * call_info.IndexCount + 10) / 20 + 3;
	const uint32_t region_size = stride * vertex_count;
	return region_size;
}

uint32_t GetIndexBufferRegionSize(const bool is_r32_uint, const DrawRegionInfo &call_info)
{
	const uint32_t index_stride = is_r32_uint ? 4 : 2;
	const uint32_t region_size = index_stride * call_info.IndexCount;
	return region_size;
}

}
