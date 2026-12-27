#pragma once

// Shared by the CommandList*.cpp files that make up the command list runtime.

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Platform/Windows/Os/System.h"
#include "Graphics/DirectX11/State/D3D11StateTracker.h"
using xxmi::d3d11::D3D11StateTracker;
using xxmi::d3d11::Stage;
using xxmi::d3d11::StageFromShaderType;

// A read from the tracker hands out borrowed pointers,
// while the callers of the Get wrappers own what they are given and release it:
template <typename T>
void add_ref_slots(T **array, const UINT count)
{
	for (UINT i = 0; i < count; i++) {
		if (array[i])
			array[i]->AddRef();
	}
}

extern std::vector<std::shared_ptr<CommandList>> dynamically_allocated_command_lists;

void invalidate_resolved_resources(CommandListState *state);

// Drops every resolve on the way in and again when it goes out of scope,
// for a function that binds, has more than one way out and evaluates expressions in between.
struct InvalidateResolvedAround {
	CommandListState *state;

	explicit InvalidateResolvedAround(CommandListState *state) : state(state) { invalidate_resolved_resources(state); }
	~InvalidateResolvedAround() { invalidate_resolved_resources(state); }
};

void SetShaderResourcesBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11ShaderResourceView *const *views);
void SetConstantBuffersBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer *const *buffers);
void SetConstantBufferRegionsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer *const *buffers, const UINT *cb_first, const UINT *cb_counts);
void GetConstantBuffersBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer **buffers, UINT *cb_offsets, UINT *cb_sizes);
void GetShaderResourcesBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11ShaderResourceView **views);
void GetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView **views);
void SetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView *const *views, const UINT *initial_counts);
// Offsets and sizes are in bytes, and a size of 0 is all of the buffer:
void set_constant_buffer_windows(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer *const *buffers, const UINT *offsets, const UINT *sizes);
void flush_pending_binds_action(xxmi::ExecutionContext &context);

bool optimise_command_list_expression(CommandListExpression &expression);
CommandListExpression &as_command_list_expression(xxmi::Expression &expression);

std::string slot_log_name(const ResourceCopyTarget &target, unsigned slot);
CustomResource* pool_element(CustomResourcePool *pool, int pool_first, unsigned index, bool is_assignment);
bool pool_source_pending(const CustomResource *element);
xxmi::BackendObject *sound_of_element(const CustomResource *element);
bool optimise_range_bounds(const ResourceCopyTarget &target);
// False when the two targets resolve to different pools:
bool locate_pool_ring(const ResourceCopyTarget &dst, const ResourceCopyTarget &src, int src_first, int dst_first, xxmi::core::PoolRingPositions *ring);

// Drops the references GetResource() took for a source that is not copied.
void release_source_info(const ResourceCopyInfo &src_info);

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

// The stride a source is read with, or 0 without one.
// Asked before the destination's own keys replace the source's.
UINT stride_of_source(ResourceCopyTargetType type, const ResourceCopyInfo &info);

// The window a source shows of its constant buffer, or all of it for any other resource.
// Asked before FillInMissingInfo, which replaces a size of 0.
xxmi::ConstantBufferWindow constant_buffer_window(const ResourceCopyInfo &info);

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
		LogInfo("Resource copy CreateCompatibleView failed: %S\n", DescribeHresult(hr).c_str());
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
