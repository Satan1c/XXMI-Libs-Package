#include "Hunting.h"

#include <string>
#include <sstream>
#include <span>
#include <D3Dcompiler.h>

#include "ScreenGrab.h"
#include "wincodec.h"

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

// Make a snapshot of the backbuffer, with the current shader disabled, as a good piece of documentation.  The name will include the hash code, making a direct shader reference.
template <typename HashType>
static void SimpleScreenShot(xxmi::d3d11::D3D11Device *pDevice, HashType hash, const char *shaderType)
{
	wchar_t fullName[MAX_PATH];
	ID3D11Texture2D *backBuffer;
	xxmi::d3d11::D3D11SwapChain *swapchain = pDevice->GetSwapChain();
	const int hash_len = sizeof(HashType) * 2;

	if (!swapchain) {
		LogOverlay(LOG_DIRE, "marking_actions=mono_snapshot: Unable to get back buffer\n");
		return;
	}

	// CoInitialize must be called for WIC to work.  We can call it multiple times, it will
	// return the S_FALSE if it's already inited.
	if (!EnsureCOM())
		LogInfo("*** Overlay call CoInitializeEx failed\n");

	HRESULT hr = swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&backBuffer);
	if (SUCCEEDED(hr))
	{
		swprintf_s(fullName, MAX_PATH, L"%ls\\%0*llx-%S.jpg", G->shaders.SHADER_PATH, hash_len, (UINT64)hash, shaderType);
		hr = DirectX::SaveWICTextureToFile(pDevice->GetPassThroughOrigContext1(), backBuffer, GUID_ContainerFormatJpeg, fullName);
		backBuffer->Release();
	}

	LogInfoW(L"  SimpleScreenShot on Mark: %s, result: %d\n", fullName, hr);
}

template <typename HashType>
static void MarkingScreenShots(HashType hash, const char *short_type)
{
	if (!hash || hash == (HashType)-1)
		return;

	if ((G->hunting.marking_actions & MarkingAction::SS_IF_PINK) &&
	   !(G->hunting.marking_mode == MarkingMode::PINK))
		return;

	// Let's now make a screen shot of the backbuffer as a good way to remember what the HLSL affects.
	// This will be with it disabled in the picture.
	if (G->hunting.marking_actions & MarkingAction::MONO_SS) {
		xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

		if (device)
			SimpleScreenShot(device, hash, short_type);
	}
}

template <typename HashType>
static void HashToClipboard(const char *type, HashType hash)
{
	HGLOBAL hMem;
	const int hash_len = sizeof(HashType) * 2;
	const size_t nt_len = hash_len + 1;

	if (!hash || hash == (HashType)-1)
		return;

	hMem = GlobalAlloc(GMEM_MOVEABLE, nt_len);
	if (!hMem)
		goto err;

	_snprintf_s((char*)GlobalLock(hMem), nt_len, nt_len, "%0*llx", hash_len, (UINT64)hash);
	GlobalUnlock(hMem);

	if (!OpenClipboard(nullptr))
		goto err_free;

	EmptyClipboard();

	if (!SetClipboardData(CF_TEXT, hMem))
		goto err_free;

	// The system now owns hMem - we must not free it
	CloseClipboard();

	LogOverlay(LOG_INFO, "> %s hash %0*llx copied to clipboard\n", type, hash_len, (UINT64)hash);
	return;

err_free:
	GlobalFree(hMem);
err:
	LogOverlay(LOG_WARNING, "> error copying %s hash %0*llx to clipboard\n", type, hash_len, (UINT64)hash);
}

void MarkVertexBuffer(void *private_data)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("vertex buffer", G->hunting.mSelectedVertexBuffer);

	MarkingScreenShots(G->hunting.mSelectedVertexBuffer, "vb");

	LogInfo(">>>> Vertex buffer marked: vertex buffer hash = %08x\n", G->hunting.mSelectedVertexBuffer);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedVertexBuffer_PixelShader.begin(); i != G->hunting.mSelectedVertexBuffer_PixelShader.end(); ++i)
		LogInfo("     visited pixel shader hash = %016I64x\n", *i);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedVertexBuffer_VertexShader.begin(); i != G->hunting.mSelectedVertexBuffer_VertexShader.end(); ++i)
		LogInfo("     visited vertex shader hash = %016I64x\n", *i);

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void MarkIndexBuffer(void *private_data)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("index buffer", G->hunting.mSelectedIndexBuffer);

	MarkingScreenShots(G->hunting.mSelectedIndexBuffer, "ib");

	LogInfo(">>>> Index buffer marked: index buffer hash = %08x\n", G->hunting.mSelectedIndexBuffer);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedIndexBuffer_PixelShader.begin(); i != G->hunting.mSelectedIndexBuffer_PixelShader.end(); ++i)
		LogInfo("     visited pixel shader hash = %016I64x\n", *i);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedIndexBuffer_VertexShader.begin(); i != G->hunting.mSelectedIndexBuffer_VertexShader.end(); ++i)
		LogInfo("     visited vertex shader hash = %016I64x\n", *i);

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

static bool MarkShaderBegin(const char *type, UINT64 selected)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return false;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	LogInfo(">>>> %s marked: %s hash = %016I64x\n", type, type, selected);

	return true;
}
static void MarkShaderEnd(const char *long_type, const char *short_type, UINT64 selected)
{
	// Clears any notices currently displayed on the overlay. This ensures that any notices that haven't timed out yet
	// (e.g. from a previous failed dump attempt) are removed so that the only messages displayed will be relevant to the current dump attempt.
	ClearNotices();

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard(long_type, selected);

	MarkingScreenShots(selected, short_type);

	// We always test if a shader is already dumped even if neither HLSL or asm dumping is enabled,
	// as this provides useful feedback on the overlay and touches the shader timestamp if it exists:
	if (!shader_already_dumped(selected, short_type)) {
		if (G->hunting.marking_actions & MarkingAction::DUMP_MASK) {
			// Copy marked shader to ShaderFixes
			CopyToFixes(selected);
		}
	}

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void MarkPixelShader(void *private_data)
{
	if (!MarkShaderBegin("pixel shader", G->hunting.mSelectedPixelShader))
		return;

	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedPixelShader_VertexBuffer.begin(); i != G->hunting.mSelectedPixelShader_VertexBuffer.end(); ++i)
		LogInfo("     visited vertex buffer hash = %08x\n", *i);
	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedPixelShader_IndexBuffer.begin(); i != G->hunting.mSelectedPixelShader_IndexBuffer.end(); ++i)
		LogInfo("     visited index buffer hash = %08x\n", *i);
	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mPixelShaderInfo[G->hunting.mSelectedPixelShader].PeerShaders.begin(); i != G->shaders_d3d11.mPixelShaderInfo[G->hunting.mSelectedPixelShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("pixel shader", "ps", G->hunting.mSelectedPixelShader);
}

void MarkVertexShader(void *private_data)
{
	if (!MarkShaderBegin("vertex shader", G->hunting.mSelectedVertexShader))
		return;

	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedVertexShader_VertexBuffer.begin(); i != G->hunting.mSelectedVertexShader_VertexBuffer.end(); ++i)
		LogInfo("     visited vertex buffer hash = %08lx\n", *i);
	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedVertexShader_IndexBuffer.begin(); i != G->hunting.mSelectedVertexShader_IndexBuffer.end(); ++i)
		LogInfo("     visited index buffer hash = %08lx\n", *i);
	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mVertexShaderInfo[G->hunting.mSelectedVertexShader].PeerShaders.begin(); i != G->shaders_d3d11.mVertexShaderInfo[G->hunting.mSelectedVertexShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("vertex shader", "vs", G->hunting.mSelectedVertexShader);
}

void MarkComputeShader(void *private_data)
{
	if (!MarkShaderBegin("compute shader", G->hunting.mSelectedComputeShader))
		return;
	MarkShaderEnd("computer shader", "cs", G->hunting.mSelectedComputeShader);
}

void MarkGeometryShader(void *private_data)
{
	if (!MarkShaderBegin("geometry shader", G->hunting.mSelectedGeometryShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mGeometryShaderInfo[G->hunting.mSelectedGeometryShader].PeerShaders.begin(); i != G->shaders_d3d11.mGeometryShaderInfo[G->hunting.mSelectedGeometryShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("geometry shader", "gs", G->hunting.mSelectedGeometryShader);
}

void MarkDomainShader(void *private_data)
{
	if (!MarkShaderBegin("domain shader", G->hunting.mSelectedDomainShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mDomainShaderInfo[G->hunting.mSelectedDomainShader].PeerShaders.begin(); i != G->shaders_d3d11.mDomainShaderInfo[G->hunting.mSelectedDomainShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("domain shader", "ds", G->hunting.mSelectedDomainShader);
}

void MarkHullShader(void *private_data)
{
	if (!MarkShaderBegin("hull shader", G->hunting.mSelectedHullShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mHullShaderInfo[G->hunting.mSelectedHullShader].PeerShaders.begin(); i != G->shaders_d3d11.mHullShaderInfo[G->hunting.mSelectedHullShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("hull shader", "hs", G->hunting.mSelectedHullShader);
}

static uint32_t LogRenderTarget(ID3D11Resource *target, const char *log_prefix)
{
	char buf[256];

	if (!target || target == (ID3D11Resource *)-1)
	{
		LogInfo("No render target selected for marking\n");
		return 0;
	}

	EnterCriticalSectionPretty(&G->locks.mResourcesLock);
	uint32_t hash = G->resources_d3d11.mResources[target].hash;
	uint32_t orig_hash = G->resources_d3d11.mResources[target].orig_hash;
	LeaveCriticalSection(&G->locks.mResourcesLock);
	struct ResourceHashInfo &info = G->resources_d3d11.mResourceInfo[orig_hash];
	StrResourceDesc(buf, 256, info);
	LogInfo("%srender target handle = %p, hash = %08lx, orig_hash = %08lx, %s\n",
		log_prefix, target, hash, orig_hash, buf);

	return orig_hash;
}

void MarkRenderTarget(void *private_data)
{
	uint32_t hash;

	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	hash = LogRenderTarget(G->hunting_d3d11.mSelectedRenderTarget, ">>>> Render target marked: ");
	for (std::set<ID3D11Resource *>::iterator i = G->hunting_d3d11.mSelectedRenderTargetSnapshotList.begin(); i != G->hunting_d3d11.mSelectedRenderTargetSnapshotList.end(); ++i)
		LogRenderTarget(*i, "       ");

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("render target", hash);

	MarkingScreenShots(hash, "rt");

	LeaveCriticalSection(&G->locks.mCriticalSection);
}
