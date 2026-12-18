#include "Hunting.h"

#include <string>
#include <sstream>
#include <span>
#include <D3Dcompiler.h>

#include "../util.h"
#include "../../../HLSLDecompiler/DecompileHLSL.h"
#include "../../../Graphics/DirectX11/Input/input.h"
#include "../globals.h"
#include "../D3D11DispatchDevice.h"
#include "../../../Core/Hunting/HuntingBuffers.h"
#include "../../../Core/Hunting/HuntingToggles.h"
#include "../../../Core/Hunting/MarkingModeCycle.h"
#include "../../../Core/Hunting/SelectionCycle.h"
#include "../../../Core/Hunting/TuneValues.h"
#include "../../../Core/Hunting/VisitedBuffers.h"
#include "../IniHandler.h"
#include "../../../D3D_Shaders/stdafx.h"
#include "profiling.h"
#include "FrameAnalysis.h"
#include "../Shaders/ShaderRegex.h"
#include "../Shaders/ShaderFixesIndex.h"
#include "HuntingInternal.h"

// Lost buffer hashes age out of the visited set, so a stale selection seeks the nearest remaining one.
template <typename ItemType>
static bool SeeksNearestBuffer(const char *type, ItemType selected)
{
	return G->hunting.overlay_buffer_hash_lifetime >= 0 && selected && (strcmp(type, "vertex buffer") == 0 || strcmp(type, "index buffer") == 0);
}

template <typename ItemType>
static void HuntNext(const char *type, std::set<ItemType> *visited,
	ItemType *selected, int *selectedPos)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int size = (int) visited->size();
	switch (xxmi::hunting::SelectNext(*visited, *selected, *selectedPos, SeeksNearestBuffer(type, *selected))) {
	case xxmi::hunting::CycleOutcome::TRAVERSED:
		LogInfo("> traversing to next %s #%d. Number of %ss in frame: %d\n",
			type, *selectedPos, type, size);
		break;
	case xxmi::hunting::CycleOutcome::STARTED:
		LogInfo("> starting at %s #%d. Number of %ss in frame: %d\n",
			type, *selectedPos, type, size);
		break;
	default:
		break;
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void NextVertexBuffer(void *private_data)
{
	HuntNext<uint32_t>("vertex buffer", &G->hunting.mVisitedVertexBuffers, &G->hunting.mSelectedVertexBuffer, &G->hunting.mSelectedVertexBufferPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexBuffer_PixelShader.clear();
	G->hunting.mSelectedVertexBuffer_VertexShader.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void NextIndexBuffer(void *private_data)
{
	HuntNext<uint32_t>("index buffer", &G->hunting.mVisitedIndexBuffers, &G->hunting.mSelectedIndexBuffer, &G->hunting.mSelectedIndexBufferPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedIndexBuffer_PixelShader.clear();
	G->hunting.mSelectedIndexBuffer_VertexShader.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void NextVertexBufferSlot(void* private_data)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int32_t& id = G->hunting.gSelectedVertexBufferSlotId;
	const uint32_t count = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;

	if (id < 0)
		id = 0;
	else if ((uint32_t)id >= count - 1)
		id = -1;
	else
		id++;

	G->hunting.mVisitedVertexBuffers.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	G->hunting.mSelectedVertexBufferPos = -1;
	G->hunting.gResetSelectedVertexBufferSlotId = true;

	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void NextPixelShader(void *private_data)
{
	HuntNext<UINT64>("pixel shader", &G->hunting.mVisitedPixelShaders, &G->hunting.mSelectedPixelShader, &G->hunting.mSelectedPixelShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedPixelShader_VertexBuffer.clear();
	G->hunting.mSelectedPixelShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void NextVertexShader(void *private_data)
{
	HuntNext<UINT64>("vertex shader", &G->hunting.mVisitedVertexShaders, &G->hunting.mSelectedVertexShader, &G->hunting.mSelectedVertexShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexShader_VertexBuffer.clear();
	G->hunting.mSelectedVertexShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void NextComputeShader(void *private_data)
{
	HuntNext<UINT64>("compute shader", &G->hunting.mVisitedComputeShaders, &G->hunting.mSelectedComputeShader, &G->hunting.mSelectedComputeShaderPos);
}
static void NextGeometryShader(void *private_data)
{
	HuntNext<UINT64>("geometry shader", &G->hunting.mVisitedGeometryShaders, &G->hunting.mSelectedGeometryShader, &G->hunting.mSelectedGeometryShaderPos);
}
static void NextDomainShader(void *private_data)
{
	HuntNext<UINT64>("domain shader", &G->hunting.mVisitedDomainShaders, &G->hunting.mSelectedDomainShader, &G->hunting.mSelectedDomainShaderPos);
}
static void NextHullShader(void *private_data)
{
	HuntNext<UINT64>("hull shader", &G->hunting.mVisitedHullShaders, &G->hunting.mSelectedHullShader, &G->hunting.mSelectedHullShaderPos);
}
static void NextRenderTarget(void *private_data)
{
	HuntNext<ID3D11Resource *>("render target", &G->hunting_d3d11.mVisitedRenderTargets, &G->hunting_d3d11.mSelectedRenderTarget, &G->hunting.mSelectedRenderTargetPos);
}

template <typename ItemType>
static void HuntPrev(const char *type, std::set<ItemType> *visited,
		ItemType *selected, int *selectedPos)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int size = (int) visited->size();
	switch (xxmi::hunting::SelectPrev(*visited, *selected, *selectedPos, SeeksNearestBuffer(type, *selected))) {
	case xxmi::hunting::CycleOutcome::TRAVERSED:
		LogInfo("> traversing to previous %s shader #%d. Number of %s shaders in frame: %d\n",
				type, *selectedPos, type, size);
		break;
	case xxmi::hunting::CycleOutcome::STARTED:
		LogInfo("> starting at %s shader #%d. Number of %s shaders in frame: %d\n",
				type, *selectedPos, type, size);
		break;
	default:
		break;
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void PrevVertexBuffer(void *private_data)
{
	if (G->hunting.mVisitedVertexBuffers.size() == 0 || G->hunting.mSelectedVertexBufferPos <= 0) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		G->hunting.mSelectedVertexBuffer = UINT32_MAX;
		G->hunting.mSelectedVertexBufferPos = INT_MAX;
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
	else {
		HuntPrev<uint32_t>("vertex buffer", &G->hunting.mVisitedVertexBuffers, &G->hunting.mSelectedVertexBuffer, &G->hunting.mSelectedVertexBufferPos);
	}
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexBuffer_PixelShader.clear();
	G->hunting.mSelectedVertexBuffer_VertexShader.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void PrevVertexBufferSlot(void* private_data)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int32_t& id = G->hunting.gSelectedVertexBufferSlotId;
	const uint32_t count = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;

	if (id < 0)
		id = count - 1;
	else if (id == 0)
		id = -1;
	else
		id--;

	G->hunting.mVisitedVertexBuffers.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	G->hunting.mSelectedVertexBufferPos = -1;
	G->hunting.gResetSelectedVertexBufferSlotId = true;

	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void PrevIndexBuffer(void *private_data)
{
	if (G->hunting.mVisitedIndexBuffers.size() == 0 || G->hunting.mSelectedIndexBufferPos <= 0) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		G->hunting.mSelectedIndexBuffer = UINT32_MAX;
		G->hunting.mSelectedIndexBufferPos = INT_MAX;
		LeaveCriticalSection(&G->locks.mCriticalSection);
	} else {
		HuntPrev<uint32_t>("index buffer", &G->hunting.mVisitedIndexBuffers, &G->hunting.mSelectedIndexBuffer, &G->hunting.mSelectedIndexBufferPos);
	}
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedIndexBuffer_PixelShader.clear();
	G->hunting.mSelectedIndexBuffer_VertexShader.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void PrevPixelShader(void *private_data)
{
	HuntPrev<UINT64>("pixel shader", &G->hunting.mVisitedPixelShaders, &G->hunting.mSelectedPixelShader, &G->hunting.mSelectedPixelShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedPixelShader_VertexBuffer.clear();
	G->hunting.mSelectedPixelShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void PrevVertexShader(void *private_data)
{
	HuntPrev<UINT64>("vertex shader", &G->hunting.mVisitedVertexShaders, &G->hunting.mSelectedVertexShader, &G->hunting.mSelectedVertexShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexShader_VertexBuffer.clear();
	G->hunting.mSelectedVertexShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
static void PrevComputeShader(void *private_data)
{
	HuntPrev<UINT64>("compute shader", &G->hunting.mVisitedComputeShaders, &G->hunting.mSelectedComputeShader, &G->hunting.mSelectedComputeShaderPos);
}
static void PrevGeometryShader(void *private_data)
{
	HuntPrev<UINT64>("geometry shader", &G->hunting.mVisitedGeometryShaders, &G->hunting.mSelectedGeometryShader, &G->hunting.mSelectedGeometryShaderPos);
}
static void PrevDomainShader(void *private_data)
{
	HuntPrev<UINT64>("domain shader", &G->hunting.mVisitedDomainShaders, &G->hunting.mSelectedDomainShader, &G->hunting.mSelectedDomainShaderPos);
}
static void PrevHullShader(void *private_data)
{
	HuntPrev<UINT64>("hull shader", &G->hunting.mVisitedHullShaders, &G->hunting.mSelectedHullShader, &G->hunting.mSelectedHullShaderPos);
}
static void PrevRenderTarget(void *private_data)
{
	HuntPrev<ID3D11Resource *>("render target", &G->hunting_d3d11.mVisitedRenderTargets, &G->hunting_d3d11.mSelectedRenderTarget, &G->hunting.mSelectedRenderTargetPos);
}
