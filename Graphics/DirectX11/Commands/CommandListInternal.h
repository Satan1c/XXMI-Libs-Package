#pragma once

// Shared by the CommandList*.cpp files that make up the command list runtime.

#include "Graphics/DirectX11/Commands/CommandList.h"

extern std::vector<std::shared_ptr<CommandList>> dynamically_allocated_command_lists;

void invalidate_resolved_resources(CommandListState *state);

// Drops every resolve on the way in and again when it goes out of scope,
// for a function that binds, has more than one way out and evaluates expressions in between.
// OWN_SLOT is for a bind that drops only the resolves of its own slot, which it does itself.
enum class ResolvedInvalidation { ALL, OWN_SLOT };

struct InvalidateResolvedAround {
	CommandListState *state;
	bool enabled;

	InvalidateResolvedAround(CommandListState *state, ResolvedInvalidation mode) : state(state), enabled(mode == ResolvedInvalidation::ALL)
	{
		if (enabled)
			invalidate_resolved_resources(state);
	}
	~InvalidateResolvedAround()
	{
		if (enabled)
			invalidate_resolved_resources(state);
	}
};

void invalidate_resolved_slot(CommandListState *state, ResourceCopyTargetType type, wchar_t shader_type, unsigned slot);

// A cb bind the runtime may have rejected is dropped from the cache by the flush,
// so the resolves of that slot are as stale as after a write.
struct ResolvedSlotInvalidator : SlotCache::DropListener {
	CommandListState *state;

	ResolvedSlotInvalidator(CommandListState *state) : state(state) {}

	void OnSlotDropped(wchar_t shader_type, unsigned slot) override
	{
		invalidate_resolved_slot(state, ResourceCopyTargetType::CONSTANT_BUFFER, shader_type, slot);
	}
};

bool optimise_command_list_expression(CommandListExpression &expression);
CommandListExpression &as_command_list_expression(xxmi::Expression &expression);

std::string slot_log_name(const ResourceCopyTarget &target, unsigned slot);
CustomResource* pool_element(CustomResourcePool *pool, int pool_first, unsigned index, bool is_assignment);

// More than any confidence accepts: a dhash has 64 bits.
constexpr unsigned NO_FILTER_MATCH = 65;
// The dhash distance of a resource the filter matches, or NO_FILTER_MATCH.
unsigned matched_filter_distance(const CommandListState *state, const xxmi::core::FilterRules &rules, ID3D11Resource *resource,
		ID3D11ShaderResourceView *view);

struct ViewInfo {
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
	bool is_buffer_view = false;
	UINT first_element = 0;
	UINT num_elements = 0;
};

ViewInfo GetViewInfo(ResourceCopyTargetType type, ID3D11View* view);
void FillInMissingInfo(ResourceCopyTargetType type, ID3D11Resource *resource, ResourceCopyInfo *info);

D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutBufferDesc(ID3D11Buffer *buf,
		D3D11_SHADER_RESOURCE_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options);
D3D11_RENDER_TARGET_VIEW_DESC* FillOutBufferDesc(const ID3D11Buffer *buf,
		D3D11_RENDER_TARGET_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options);
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutBufferDesc(ID3D11Buffer *buf,
		D3D11_UNORDERED_ACCESS_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options);
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutBufferDesc(const ID3D11Buffer *buf,
		const D3D11_DEPTH_STENCIL_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options);
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex1DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex1DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex1DDesc(
		D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex1DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex2DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex2DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex2DDesc(
		D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex2DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format);
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex3DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		DXGI_FORMAT format);
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex3DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		DXGI_FORMAT format);
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex3DDesc(
		const D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		DXGI_FORMAT format);
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex3DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		DXGI_FORMAT format);

template <typename ViewType,
	 typename DescType,
	 HRESULT (__stdcall ID3D11Device::*CreateView)(THIS_
			 ID3D11Resource *pResource,
			 const DescType *pDesc,
			 ViewType **ppView)
	>
static ID3D11View* _CreateCompatibleView(ID3D11Resource *resource, CommandListState *state,
		const ResourceCopyInfo &info, ResourceCopyOptions options)
{
	D3D11_RESOURCE_DIMENSION dimension;
	ID3D11Buffer *buf;
	ID3D11Texture1D *tex1d;
	ID3D11Texture2D *tex2d;
	D3D11_TEXTURE1D_DESC tex1d_desc;
	D3D11_TEXTURE2D_DESC tex2d_desc;
	ViewType *view = nullptr;
	DescType view_desc, *pDesc = nullptr;
	HRESULT hr;

	resource->GetType(&dimension);
	switch(dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			// In the case of a buffer type resource we must specify the description as DirectX doesn't have enough information from the buffer alone to create a view.

			view_desc.Format = info.format;

			buf = static_cast<ID3D11Buffer*>(resource);
			pDesc = FillOutBufferDesc(buf, &view_desc, info.stride, info.offset, info.size, options);

			// This should already handle things like:
			// - Copying a vertex buffer to a SRV or constant buffer;
			// - Copying an index buffer to a SRV;
			// - Copying structured buffers;
			// - Copying regular buffers

			// TODO: Support UAV flags like append/consume and SRV BufferEx views
			break;

		// We now also fill out the view description for textures as well.
		// We used to create fully typed resources and leave this up to DX,
		// but there were some situations where that would not work (depth buffers need different types depending on where they are bound,
		// some MSAA resources could not be created),
		// so we now create typeless resources and therefore have to fill out the view description to set the type.
		// We could potentially do this for only the cases where we need (i.e. depth buffer formats),
		// but I want to do this for everything because it's so damn overly complex that typos are ensured,
		// so this way it will at least get more exposure and I can find the bugs sooner:
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			tex1d = static_cast<ID3D11Texture1D*>(resource);
			tex1d->GetDesc(&tex1d_desc);
			pDesc = FillOutTex1DDesc(&view_desc, &tex1d_desc, info.format);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			tex2d = static_cast<ID3D11Texture2D*>(resource);
			tex2d->GetDesc(&tex2d_desc);
			pDesc = FillOutTex2DDesc(&view_desc, &tex2d_desc, info.format);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			pDesc = FillOutTex3DDesc(&view_desc, info.format);
			break;
	}

	hr = (state->mOrigDevice1->*CreateView)(resource, pDesc, &view);
	if (FAILED(hr)) {
		LogInfo("Resource copy CreateCompatibleView failed: %x\n", hr);
		if (pDesc)
			LogViewDesc(pDesc);
		LogResourceDesc(resource);
		return nullptr;
	}

	if (pDesc)
		LogDebugViewDesc(pDesc);

	return view;
}

ID3D11View* CreateCompatibleView(const ResourceCopyTarget *dst, ID3D11Resource *resource,
		CommandListState *state, const ResourceCopyInfo &info, ResourceCopyOptions options);
void RecreateCompatibleResource(
		wstring *ini_line,
		const ResourceCopyTarget *src, // May be null
		ResourceCopyTarget *dst, // May be null
		ID3D11Resource *src_resource,
		ID3D11Resource **dst_resource,
		ResourcePool *resource_pool,
		ID3D11View *src_view,
		ID3D11View **dst_view,
		CommandListState *state,
		ResourceCopyOptions options,
		UINT stride,
		UINT offset,
		DXGI_FORMAT format,
		UINT *buf_src_size,
		UINT *buf_dst_size);
UINT get_resource_bind_flags(ID3D11Resource *resource);
bool ViewMatchesResource(ID3D11View *view, const ID3D11Resource *resource);

// Frame analysis log line per slot. Guarded so the name formatting isn't paid for on every run:
#define SLOT_RANGE_LOG(state, fmt, ...) \
	do { \
		if (G->analysis.analyse_frame) \
			COMMAND_LIST_LOG(state, fmt, __VA_ARGS__); \
	} while (0)

const char* copy_type_name(ResourceCopyOptions options);

void GetUnorderedAccessViewsBatch(ID3D11DeviceContext1 *context, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView **views);

void SetUnorderedAccessViewsBatch(ID3D11DeviceContext1 *context, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView *const *views, const UINT *initial_counts);
