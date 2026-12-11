// Core/DrawRegionMath.h
#pragma once

// VB/IB region math moved from
// Graphics/DirectX11/Resources/ResourceHash.cpp
// (GetVertexBufferRegionOffset:2712, GetIndexBufferRegionOffset:2718,
// GetVertexBufferRegionSize:2727, GetIndexBufferRegionSize:2738). Pure math
// on the draw-call count fields; DXGI_FORMAT collapses to the single
// comparison the code makes (R32_UINT -> stride 4, else 2).

#include <cstdint>

namespace xxmi {

// The DrawCallInfo fields the region math reads:
struct DrawRegionInfo {
	uint32_t VertexCount = 0;
	uint32_t IndexCount = 0;
	uint32_t FirstVertex = 0;
	uint32_t FirstIndex = 0;
};

uint32_t GetVertexBufferRegionOffset(uint32_t stride, const DrawRegionInfo &call_info, uint32_t byte_offset);
uint32_t GetIndexBufferRegionOffset(bool is_r32_uint, const DrawRegionInfo &call_info, uint32_t byte_offset);
uint32_t GetVertexBufferRegionSize(uint32_t stride, const DrawRegionInfo &call_info);
uint32_t GetIndexBufferRegionSize(bool is_r32_uint, const DrawRegionInfo &call_info);

}
