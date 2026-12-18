// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:

#include "../../../Platform/Windows/Os/lock.h"

#include "FrameAnalysis.h"
#include "../D3D11Device.h"
#include "../globals.h"
#include "../../../Graphics/DirectX11/Input/input.h"

#include <ScreenGrab.h>
#include <wincodec.h>
#include <Strsafe.h>
#include <stdarg.h>
#include <Shlwapi.h>

#include <locale>

// For windows shortcuts:
#include <shobjidl.h>
#include <shlguid.h>

#include <stdexcept>

#include <DirectXTex.h>
#include "FrameAnalysisInternal.h"

void FrameAnalysisContext::_DumpCBs(char shader_type, bool compute,
	ID3D11Buffer *buffers[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT])
{
	wchar_t filename[MAX_PATH];
	HRESULT hr;
	UINT i;

	for (i = 0; i < D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT && G->analysis.analyse_frame; i++) {
		if (!buffers[i])
			continue;

		hr = FrameAnalysisFilename(filename, MAX_PATH, compute, L"cb", shader_type, i, buffers[i]);
		if (SUCCEEDED(hr)) {
			DumpResource(buffers[i], filename,
					FrameAnalysisOptions::DUMP_CB, i,
					DXGI_FORMAT_UNKNOWN, 0, 0);
		}

		buffers[i]->Release();
	}
}

void FrameAnalysisContext::_DumpTextures(char shader_type, bool compute,
	ID3D11ShaderResourceView *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT], const ShaderBindings* bindings)
{
	ID3D11Resource *resource;
	D3D11_SHADER_RESOURCE_VIEW_DESC view_desc;
	wchar_t filename[MAX_PATH];
	HRESULT hr;
	UINT i;

	for (i = 0; i < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT && G->analysis.analyse_frame; i++) {
		if (!views[i])
			continue;

		if (i == G->config.IniParamsReg) {
			FALogInfo(L"Skipped 3DMigoto resource in slot %Cs-t%i\n", shader_type, i);
			continue;
		}

		if (bindings && bindings->resources[i].type == ShaderResourceType::NONE) {
			FALogInfo(L"Skipped undeclared resource in slot %Cs-t%i\n", shader_type, i);
			views[i]->Release();
			continue;
		}

		views[i]->GetResource(&resource);
		if (!resource) {
			views[i]->Release();
			continue;
		}

		views[i]->GetDesc(&view_desc);

		// TODO: process description to get offset, strides & size for buffer & bufferex type SRVs and pass down to dump routines,
		// although I have no idea how to determine which of the entries in the two D3D11_BUFFER_SRV unions will be valid.

		hr = FrameAnalysisFilename(filename, MAX_PATH, compute, L"t", shader_type, i, resource);
		if (SUCCEEDED(hr)) {
			DumpResource(resource, filename,
					FrameAnalysisOptions::DUMP_SRV, i,
					view_desc.Format, 0, 0);
		}

		resource->Release();
		views[i]->Release();
	}
}

void FrameAnalysisContext::DumpCBs(bool compute)
{
	ID3D11Buffer *buffers[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];

	if (compute) {
		if (mCurrentComputeShader) {
			GetPassThroughOrigContext1()->CSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('c', compute, buffers);
		}
	} else {
		if (mCurrentVertexShader) {
			GetPassThroughOrigContext1()->VSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('v', compute, buffers);
		}
		if (mCurrentHullShader) {
			GetPassThroughOrigContext1()->HSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('h', compute, buffers);
		}
		if (mCurrentDomainShader) {
			GetPassThroughOrigContext1()->DSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('d', compute, buffers);
		}
		if (mCurrentGeometryShader) {
			GetPassThroughOrigContext1()->GSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('g', compute, buffers);
		}
		if (mCurrentPixelShader) {
			GetPassThroughOrigContext1()->PSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, buffers);
			_DumpCBs('p', compute, buffers);
		}
	}
}

void FrameAnalysisContext::DumpMesh(DrawCallInfo *call_info)
{
	bool dump_ibs = !!(analyse_options & FrameAnalysisOptions::DUMP_IB);
	bool dump_vbs = !!(analyse_options & FrameAnalysisOptions::DUMP_VB);
	ID3D11Buffer *staged_ib = nullptr;
	DXGI_FORMAT ib_fmt = DXGI_FORMAT_UNKNOWN;
	UINT ib_off = 0;

	// If we are dumping vertex buffers as text and an indexed draw call was in use, we also need to dump
	// (or at the very least stage) the index buffer so that we can determine the maximum vertex count to dump to keep the text files small.
	// This is not applicable when only dumping vertex buffers as binary, since we always dump the entire buffer in that case.
	if (dump_vbs && (analyse_options & FrameAnalysisOptions::FMT_BUF_TXT) && call_info->IndexCount)
		dump_ibs = true;

	if (dump_ibs)
		DumpIB(call_info, &staged_ib, &ib_fmt, &ib_off);

	if (dump_vbs)
		DumpVBs(call_info, staged_ib, ib_fmt, ib_off);

	if (staged_ib)
		staged_ib->Release();
}

static bool vb_slot_in_layout(int slot, const xxmi::d3d11::D3D11InputLayout* layout)
{
	if (!layout)
		return true;

	const D3D11_INPUT_ELEMENT_DESC* elements = layout->GetElements();
	UINT count = layout->GetElementCount();

	for (UINT i = 0; i < count; ++i)
	{
		if (elements[i].InputSlot == slot)
			return true;
	}

	return false;
}

void FrameAnalysisContext::DumpVBs(DrawCallInfo *call_info, ID3D11Buffer *staged_ib, DXGI_FORMAT ib_fmt, UINT ib_off)
{
	ID3D11Buffer *buffers[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
	UINT strides[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
	UINT offsets[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	wchar_t filename[MAX_PATH];
	HRESULT hr;
	UINT i, first = 0, count = 0;
	xxmi::d3d11::D3D11InputLayout* layout = nullptr;

	if (call_info) {
		first = call_info->FirstVertex;
		count = call_info->VertexCount;
	}

	// The format of each vertex buffer cannot be obtained from this call. Rather, it is available in the input layout assigned to the pipeline,
	// and there is no API to get the layout description, so D3D11InputLayout caches the original descriptors when the layout is created.
	IAGetInputLayout(reinterpret_cast<ID3D11InputLayout**>(&layout));

	GetPassThroughOrigContext1()->IAGetVertexBuffers(0, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT, buffers, strides, offsets);
	GetPassThroughOrigContext1()->IAGetPrimitiveTopology(&topology);

	for (i = 0; i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT; i++) {
		uint32_t region_hash;

		if (!buffers[i])
			continue;

		// Skip this vertex buffer if it is not used in the IA layout:
		if (!vb_slot_in_layout(i, layout))
			goto continue_release;

		region_hash = 0;
		if (G->resources.track_region_hashes && strides[i]) {
			UINT region_offset = GetVertexBufferRegionOffset(strides[i], call_info, offsets[i]);
			UINT region_size = GetVertexBufferRegionSize(strides[i], call_info);
			region_hash = GetRegionHash(this, buffers[i], region_offset, region_size);
		}

		hr = FrameAnalysisFilename(filename, MAX_PATH, false, L"vb", 0, i, buffers[i], region_hash);
		if (SUCCEEDED(hr)) {
			DumpBuffer(buffers[i], filename,
				FrameAnalysisOptions::DUMP_VB, i,
				ib_fmt, strides[i], offsets[i],
				first, count, layout, topology,
				call_info, nullptr, staged_ib, ib_off);
		}

continue_release:
		buffers[i]->Release();
	}

	if (layout)
		layout->Release();
}

void FrameAnalysisContext::DumpIB(DrawCallInfo *call_info, ID3D11Buffer **staged_ib, DXGI_FORMAT *format, UINT *offset)
{
	ID3D11Buffer *buffer = nullptr;
	wchar_t filename[MAX_PATH];
	HRESULT hr;
	UINT first = 0, count = 0;
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

	if (call_info) {
		first = call_info->FirstIndex;
		count = call_info->IndexCount;
	}

	GetPassThroughOrigContext1()->IAGetIndexBuffer(&buffer, format, offset);
	if (!buffer)
		return;
	GetPassThroughOrigContext1()->IAGetPrimitiveTopology(&topology);

	uint32_t region_hash = 0;
	if (G->resources.track_region_hashes) {
		UINT region_offset = GetIndexBufferRegionOffset(*format, call_info, *offset);
		UINT region_size = GetIndexBufferRegionSize(*format, call_info);
		region_hash = GetRegionHash(this, buffer, region_offset, region_size);
	}

	hr = FrameAnalysisFilename(filename, MAX_PATH, false, L"ib", 0, -1, buffer, region_hash);
	if (SUCCEEDED(hr)) {
		DumpBuffer(buffer, filename,
				FrameAnalysisOptions::DUMP_IB, -1,
				*format, 0, *offset, first, count, nullptr,
				topology, call_info, staged_ib, nullptr, 0);
	}

	buffer->Release();
}

void FrameAnalysisContext::DumpTextures(bool compute)
{
	ID3D11ShaderResourceView *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];

	if (compute) {
		if (mCurrentComputeShader) {
			GetPassThroughOrigContext1()->CSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('c', compute, views, nullptr);
		}
	} else {
		if (mCurrentVertexShader) {
			GetPassThroughOrigContext1()->VSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('v', compute, views, nullptr);
		}
		if (mCurrentHullShader) {
			GetPassThroughOrigContext1()->HSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('h', compute, views, nullptr);
		}
		if (mCurrentDomainShader) {
			GetPassThroughOrigContext1()->DSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('d', compute, views, nullptr);
		}
		if (mCurrentGeometryShader) {
			GetPassThroughOrigContext1()->GSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('g', compute, views, nullptr);
		}
		if (mCurrentPixelShader) {
			ShaderBindings* bindings = nullptr;
			auto it = G->shaders_d3d11.mShaderBindingsCache.find(mCurrentPixelShader);
			if (it != G->shaders_d3d11.mShaderBindingsCache.end())
				bindings = &it->second;
			GetPassThroughOrigContext1()->PSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);
			_DumpTextures('p', compute, views, bindings);
		}
	}
}

void FrameAnalysisContext::DumpRenderTargets()
{
	UINT i;
	ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
	ID3D11Resource *resource;
	D3D11_RENDER_TARGET_VIEW_DESC view_desc;
	wchar_t filename[MAX_PATH];
	HRESULT hr;

	GetPassThroughOrigContext1()->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, nullptr);

	for (i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT && G->analysis.analyse_frame; ++i) {
		if (!rtvs[i])
			continue;

		rtvs[i]->GetResource(&resource);
		if (!resource) {
			rtvs[i]->Release();
			continue;
		}

		rtvs[i]->GetDesc(&view_desc);

		// TODO: process description to get offset, strides & size for buffer type RTVs and pass down to dump routines,
		// although I have no idea how to determine which of the entries in the two D3D11_BUFFER_RTV unions will be valid.

		hr = FrameAnalysisFilename(filename, MAX_PATH, false, L"o", 0, i, resource);
		if (SUCCEEDED(hr)) {
			DumpResource(resource, filename,
					FrameAnalysisOptions::DUMP_RT, i,
					view_desc.Format, 0, 0);
		}

		resource->Release();
		rtvs[i]->Release();
	}
}

void FrameAnalysisContext::DumpDepthStencilTargets()
{
	ID3D11DepthStencilView *dsv = nullptr;
	ID3D11Resource *resource = nullptr;
	D3D11_DEPTH_STENCIL_VIEW_DESC view_desc;
	wchar_t filename[MAX_PATH];
	HRESULT hr;

	GetPassThroughOrigContext1()->OMGetRenderTargets(0, nullptr, &dsv);
	if (!dsv)
		return;

	dsv->GetResource(&resource);
	if (!resource) {
		dsv->Release();
		return;
	}

	dsv->GetDesc(&view_desc);

	hr = FrameAnalysisFilename(filename, MAX_PATH, false, L"oD", 0, -1, resource);
	if (SUCCEEDED(hr)) {
		DumpResource(resource, filename, FrameAnalysisOptions::DUMP_DEPTH,
				-1, view_desc.Format, 0, 0);
	}

	resource->Release();
	dsv->Release();
}

void FrameAnalysisContext::DumpUAVs(bool compute)
{
	UINT i;
	ID3D11UnorderedAccessView *uavs[D3D11_PS_CS_UAV_REGISTER_COUNT];
	ID3D11Resource *resource;
	D3D11_UNORDERED_ACCESS_VIEW_DESC view_desc;
	wchar_t filename[MAX_PATH];
	HRESULT hr;

	if (compute)
		GetPassThroughOrigContext1()->CSGetUnorderedAccessViews(0, D3D11_PS_CS_UAV_REGISTER_COUNT, uavs);
	else
		GetPassThroughOrigContext1()->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, D3D11_PS_CS_UAV_REGISTER_COUNT, uavs);

	for (i = 0; i < D3D11_PS_CS_UAV_REGISTER_COUNT && G->analysis.analyse_frame; ++i) {
		if (!uavs[i])
			continue;

		uavs[i]->GetResource(&resource);
		if (!resource) {
			uavs[i]->Release();
			continue;
		}

		uavs[i]->GetDesc(&view_desc);

		// TODO: process description to get offset & size for buffer
		// type UAVs and pass down to dump routines.

		hr = FrameAnalysisFilename(filename, MAX_PATH, compute, L"u", 0, i, resource);
		if (SUCCEEDED(hr)) {
			DumpResource(resource, filename,
					FrameAnalysisOptions::DUMP_RT, i,
					view_desc.Format, 0, 0);
		}

		resource->Release();
		uavs[i]->Release();
	}
}
