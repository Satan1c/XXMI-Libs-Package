#pragma once

#include <d3d11_1.h>
#include <vector>

#include "../Common/GraphicsMetadata.h"

using xxmi::DrawCall;

struct DrawCallInfo : xxmi::DrawMetadata
{
	ID3D11Buffer **indirect_buffer;
	bool skip, hunting_skip;

	// The load gates that skipped this draw's pre list, for its post list to skip as well:
	std::vector<const void*> skipped_pre_gates;

	DrawCallInfo() :
		indirect_buffer(nullptr),
		skip(false),
		hunting_skip(false)
	{}

	DrawCallInfo(DrawCall type,
			UINT VertexCount, UINT IndexCount, UINT InstanceCount,
			UINT FirstVertex, UINT FirstIndex, UINT FirstInstance,
			ID3D11Buffer **indirect_buffer, UINT args_offset,
			UINT ThreadGroupCountX = 0, UINT ThreadGroupCountY = 0, UINT ThreadGroupCountZ = 0) :
		DrawMetadata{type, VertexCount, IndexCount, InstanceCount, FirstVertex, FirstIndex, FirstInstance,
			ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ, args_offset},
		indirect_buffer(indirect_buffer),
		skip(false),
		hunting_skip(false)
	{}
};
