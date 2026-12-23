// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"

void FrameAnalysisChangeOptionsCommand::run(xxmi::ExecutionContext &context)
{
	const CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	state->mContext->FrameAnalysisTrigger(analyse_options);
}

bool FrameAnalysisChangeOptionsCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	return (G->hunting.hunting == HUNTING_MODE_DISABLED || G->analysis.frame_analysis_registered == false);
}

ViewInfo GetViewInfo(const ResourceCopyTargetType type, ID3D11View* view)
{
	ViewInfo info;

	if (!view)
		return info;

	switch (type) 
	{
	case ResourceCopyTargetType::SHADER_RESOURCE: 
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC desc;
		static_cast<ID3D11ShaderResourceView*>(view)->GetDesc(&desc);

		info.format = desc.Format;

		if (desc.ViewDimension == D3D11_SRV_DIMENSION_BUFFER ||
			desc.ViewDimension == D3D11_SRV_DIMENSION_BUFFEREX) {
			info.is_buffer_view = true;
			info.first_element = desc.Buffer.FirstElement;
			info.num_elements = desc.Buffer.NumElements;
		}

		break;
	}
	case ResourceCopyTargetType::RENDER_TARGET: 
	{
		D3D11_RENDER_TARGET_VIEW_DESC desc;
		static_cast<ID3D11RenderTargetView*>(view)->GetDesc(&desc);

		info.format = desc.Format;

		if (desc.ViewDimension == D3D11_RTV_DIMENSION_BUFFER) {
			info.is_buffer_view = true;
			info.first_element = desc.Buffer.FirstElement;
			info.num_elements = desc.Buffer.NumElements;
		}

		break;
	}
	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
	{
		D3D11_DEPTH_STENCIL_VIEW_DESC desc;
		static_cast<ID3D11DepthStencilView*>(view)->GetDesc(&desc);

		info.format = desc.Format;

		// DSVs cannot represent buffers.
		break;
	}
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
	{
		D3D11_UNORDERED_ACCESS_VIEW_DESC desc;
		static_cast<ID3D11UnorderedAccessView*>(view)->GetDesc(&desc);

		info.format = desc.Format;

		if (desc.ViewDimension == D3D11_UAV_DIMENSION_BUFFER) {
			info.is_buffer_view = true;
			info.first_element = desc.Buffer.FirstElement;
			info.num_elements = desc.Buffer.NumElements;
		}

		break;
	}
	}

	return info;
}

static DXGI_FORMAT GetTextureFormat(ID3D11Resource* resource, D3D11_RESOURCE_DIMENSION dimension)
{
	switch (dimension) 
	{
	case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
	{
		D3D11_TEXTURE1D_DESC desc;
		static_cast<ID3D11Texture1D*>(resource)->GetDesc(&desc);
		return desc.Format;
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
	{
		D3D11_TEXTURE2D_DESC desc;
		static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
		return desc.Format;
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
	{
		D3D11_TEXTURE3D_DESC desc;
		static_cast<ID3D11Texture3D*>(resource)->GetDesc(&desc);
		return desc.Format;
	}
	default:
		// Buffers do not have a DXGI_FORMAT in their resource description.
		return DXGI_FORMAT_UNKNOWN;
	}
}

void FillInMissingInfo(const ResourceCopyTargetType type, ID3D11Resource *resource, ResourceCopyInfo *info)
{
	ID3D11View *view = info->view;
	UINT *stride = &info->stride;
	UINT *offset = &info->offset;
	UINT *buf_size = &info->size;
	DXGI_FORMAT *format = &info->format;
	D3D11_RESOURCE_DIMENSION dimension;

	resource->GetType(&dimension);

	// Some of these values may already have been supplied by the caller.
	// Only fill in missing values, preserving explicitly provided information.

	// First get information intrinsic to the resource itself.
	if (dimension == D3D11_RESOURCE_DIMENSION_BUFFER) {
		D3D11_BUFFER_DESC desc;
		static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);

		// Do not allow an existing buffer size to exceed the actual resource size.
		// Otherwise, use the complete buffer.
		if (*buf_size)
			*buf_size = std::min(*buf_size, desc.ByteWidth);
		else
			*buf_size = desc.ByteWidth;

		// Structured buffers provide their element size directly.
		if (!*stride)
			*stride = desc.StructureByteStride;
	}

	if (view) {
		// Extract format and, when applicable, buffer range information from the view.
		const ViewInfo view_info = GetViewInfo(type, view);

		// Preserve a caller-provided format; otherwise prefer the format of the view,
		// since a view may reinterpret the underlying resource.
		if (*format == DXGI_FORMAT_UNKNOWN)
			*format = view_info.format;

		// For typed buffers, the DXGI format determines the element size.
		// Structured buffers already obtained their stride from the resource description above.
		if (!*stride)
			*stride = dxgi_format_size(*format);

		// FirstElement and NumElements are meaningful only for buffer views.
		// Calculate these after determining the stride because both values are expressed in elements rather than bytes.
		if (view_info.is_buffer_view) {
			if (!*offset)
				*offset =
				view_info.first_element * *stride;

			if (!*buf_size)
				*buf_size =
				view_info.num_elements * *stride + *offset;
		}
	}
	else if (*format == DXGI_FORMAT_UNKNOWN) {
		// With no view available, fall back to the texture's native format.
		// This is important for resources such as the back buffer, which may not have an associated view.
		*format = GetTextureFormat(resource, dimension);
	}

	if (!*stride) {
		// This catches unstructured typed buffers, such as Index Buffers,
		// which may not have a structured stride but do have a DXGI format.
		*stride = dxgi_format_size(*format);

		// Constant Buffers and other unformatted,
		// unstructured buffers have neither a format-derived element size nor StructureByteStride.
		// In that case, treat the whole buffer as one element.
		if (!*stride)
			*stride = *buf_size;
	}
}

void FrameAnalysisDumpCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	ResourceCopyInfo info;

	// Fast exit if frame analysis is currently inactive:
	if (!G->analysis.analyse_frame)
		return;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	// A range dumps every slot or pool element in turn:
	int first = 0;
	unsigned count = 1;
	if (target.IsRange() && !target.ResolveRange(state, &first, &count))
		return;

	for (unsigned i = 0; i < count; i++) {
		wstring name = target_name;
		// Each element of a range is named by a local target, rather than rewriting the command's own,
		// which every context running it shares:
		ResourceCopyTarget element;
		ResourceCopyTarget &source = target.IsRange() ? element : target;

		if (target.IsRange()) {
			int index = first + static_cast<int>(i);

			name += L"-" + std::to_wstring(index);
			if (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE) {
				// GetResource(id, template_lookup, use_ring_index, is_assignment). Range bounds are element indices on every pool type,
				// so bypass fifo / spatial key lookup, and dumping an element does not count as updating it:
				element.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
				element.SetCustomResource(target.custom_resource_pool->GetResource(static_cast<float>(index), false, true, false));
			} else {
				element.spec.type = target.spec.type;
				element.spec.shader_type = target.spec.shader_type;
				element.spec.slot = static_cast<unsigned>(index);
				element.spec.game_binding = target.spec.game_binding;
			}
		}

		ID3D11Resource *resource = source.GetResource(state, &info);
		if (!resource) {
			COMMAND_LIST_LOG(state, "  No resource to dump (%S)\n", name.c_str());
			continue;
		}

		// Fill in any missing info before handing it to frame analysis.
		// The format is particularly important to try to avoid saving TYPELESS resources:
		FillInMissingInfo(target.spec.type, resource, &info);

		state->mContext->FrameAnalysisDump(resource, analyse_options, name.c_str(), info.format, info.stride, info.offset);

		resource->Release();
		if (info.view)
			info.view->Release();
		info = ResourceCopyInfo();
	}
}

bool FrameAnalysisDumpCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	return (G->hunting.hunting == HUNTING_MODE_DISABLED || G->analysis.frame_analysis_registered == false);
}

void Draw3DMigotoOverlayCommand::run(xxmi::ExecutionContext &context)
{
	const CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "[%S] special = draw_3dmigoto_overlay\n", ini_section.c_str());

	const xxmi::d3d11::D3D11SwapChain *swapchain = state->mDevice->GetSwapChain();
	if (swapchain->mOverlay) {
		swapchain->mOverlay->DrawOverlay();
		G->hunting.suppress_overlay = true;
	}
}
