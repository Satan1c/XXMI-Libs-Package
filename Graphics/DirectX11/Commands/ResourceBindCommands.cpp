// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Core/Expressions/Expressions.h"
#include <memory>
#include <utility>
#include "Graphics/DirectX11/Commands/PendingBinds.h"
#include "Graphics/DirectX11/Commands/SavedComputeSlots.h"
#include "Core/BoundSlots.h"
#include "Core/Logging/log.h"
#include <typeinfo>

// Stream output and render targets are driven a whole array at a time:
// D3D11 has no call that reads or writes one slot of either,
// and nothing in D3D11Context shadows their state,
// so the device is the only place the current bindings can be read back from.
// SOSetTargets() and OMSetRenderTargets() pass straight through.
//
// A command that drives one slot therefore reads the array,
// swaps its one entry, sets the array again,
// and drops the references the Get call handed it.
//
// The two helpers below hold the reference counting that goes with that,
// rather than each case repeating it.
// Repeating it is how a stream output bind came to over-release a buffer.

// The slot wanted out of an array that was read with a count of slot + 1,
// having dropped the references on the slots below it.
// The one returned still carries the reference the Get call took,
// which the caller passes on.
template <typename T>
static T* take_slot(T **array, unsigned slot)
{
	for (unsigned i = 0; i < slot; i++) {
		if (array[i]) {
			array[i]->Release();
			array[i] = nullptr;
		}
	}
	return array[slot];
}

// Drops the references a Get call took on an array of slots,
// keeping the one the caller has since overwritten with an object of its own:
// that slot holds a reference the caller still owns,
// and the Set call has taken its own.
// With no slot to keep, every reference is dropped.
template <typename T>
static void release_slots(T **array, unsigned count, unsigned keep = UINT_MAX)
{
	for (unsigned i = 0; i < count; i++) {
		if (i != keep && array[i])
			array[i]->Release();
	}
}

// The resource a view a Get call just handed us is of,
// passing the view's reference on to the caller through *view.
// A view of nothing is released here and reads as no resource at all,
// which is also what an empty slot reads as.
static ID3D11Resource *resource_from_view(ID3D11View *slot_view, ResourceCopyInfo *info)
{
	ID3D11Resource *res = nullptr;

	if (!slot_view)
		return nullptr;

	slot_view->GetResource(&res);
	if (!res) {
		slot_view->Release();
		return nullptr;
	}

	info->view = slot_view;
	return res;
}

// A resource the fork holds itself, rather than one read back from the pipeline:
// the caller is given a reference of its own on both it and its view,
// since it releases what it is handed and these have to outlive that.
static ID3D11Resource *share_resource(ID3D11Resource *res, ID3D11View *held_view, ResourceCopyInfo *info)
{
	if (held_view)
		held_view->AddRef();
	info->view = held_view;

	if (res)
		res->AddRef();
	return res;
}

static void LogUnknownShaderType(wchar_t shader_type);

// The parser only takes the letters of the six stages, so any other is a bug:
// it is reported, and the slots read as empty.
static bool find_game_binding_stage(const ResourceTargetSpec &spec, Stage *stage)
{
	if (StageFromShaderType(spec.shader_type, stage))
		return true;

	LogUnknownShaderType(spec.shader_type);
	return false;
}

// What a range of t slots holds, or what the game last bound to it for a src- target.
// The caller passes null views, which stay null when the stage does not exist.
static void read_shader_resources(CommandListState *state, const ResourceTargetSpec &spec, unsigned first, unsigned count,
		ID3D11ShaderResourceView **views)
{
	if (spec.game_binding) {
		Stage stage;
		if (find_game_binding_stage(spec, &stage))
			state->mContext->mGameBindings.GetShaderResources(stage, first, count, views);
		return;
	}

	FlushD3D11ScriptSlots(state);
	GetShaderResourcesBatch(state->mContext->mTracker, spec.shader_type, first, count, views);
}

// The same for cb slots, with the offsets and sizes in bytes.
static void read_constant_buffers(CommandListState *state, const ResourceTargetSpec &spec, unsigned first, unsigned count,
		ID3D11Buffer **buffers, UINT *offsets, UINT *sizes)
{
	if (spec.game_binding) {
		Stage stage;
		if (find_game_binding_stage(spec, &stage))
			state->mContext->mGameBindings.GetConstantBuffers(stage, first, count, buffers, offsets, sizes);
	} else {
		FlushD3D11ScriptSlots(state);
		GetConstantBuffersBatch(state->mContext->mTracker, spec.shader_type, first, count, buffers, offsets, sizes);
	}

	// FirstConstant and NumConstants (bound via VSSetConstantBuffers1) count constants of 16 bytes (4 * 32-bit components).
	for (unsigned i = 0; i < count; i++) {
		offsets[i] *= 16;
		sizes[i] *= 16;
	}
}

ID3D11Resource *ResourceCopyTarget::GetResource(CommandListState *state, ResourceCopyInfo *info, ResourceCopyTarget *dst,
		CustomResource *resolved_custom)
{
	xxmi::d3d11::D3D11Device *mDevice = state->mDevice;
	ID3D11Device1 *mOrigDevice1 = state->mOrigDevice1;
	ID3D11DeviceContext1 *mOrigContext1 = state->mOrigContext1;
	ID3D11Resource *res = nullptr;
	ID3D11Buffer *buf = nullptr;
	ID3D11Buffer *so_bufs[D3D11_SO_STREAM_COUNT];
	ID3D11ShaderResourceView *resource_view = nullptr;
	ID3D11RenderTargetView *render_view[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
	ID3D11DepthStencilView *depth_view = nullptr;
	ID3D11UnorderedAccessView *unordered_view = nullptr;
	D3D11_BIND_FLAG bind_flags = static_cast<D3D11_BIND_FLAG>(0);
	D3D11_RESOURCE_MISC_FLAG misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(0);

	// Shadows the member for the dynamic slot case (ps-t[$i]):
	const unsigned slot = ResolveSlot(state);
	if (slot == UINT_MAX)
		return nullptr;

	switch(spec.type) {
	case ResourceCopyTargetType::CONSTANT_BUFFER:
	{
		// Not written by the call for a stage it does not know, which is a bug:
		// keep the unit conversion from working on garbage.
		info->offset = 0;
		info->size = 0;

		read_constant_buffers(state, spec, slot, 1, &buf, &info->offset, &info->size);

		return buf;
	}
	case ResourceCopyTargetType::SHADER_RESOURCE:
		read_shader_resources(state, spec, slot, 1, &resource_view);
		return resource_from_view(resource_view, info);

	// TODO: case ResourceCopyTargetType::SAMPLER: // Not an ID3D11Resource, need to think about this one
	// TODO: 	break;

	case ResourceCopyTargetType::VERTEX_BUFFER:
		// TODO: If copying this to a constant buffer, provide some
		// means to get the strides + offsets from within the shader.
		// Perhaps as an IniParam, or in another constant buffer?
		if (spec.game_binding) {
			state->mContext->mGameBindings.GetVertexBuffer(slot, &buf, &info->stride, &info->offset);
			return buf;
		}

		state->mContext->mTracker.VertexBuffers(slot, 1, &buf, &info->stride, &info->offset);
		if (buf)
			buf->AddRef();
		return buf;

	case ResourceCopyTargetType::INDEX_BUFFER:
		// TODO: Similar comment as vertex buffers above, provide a
		// means for a shader to get format + offset.
		if (spec.game_binding) {
			state->mContext->mGameBindings.GetIndexBuffer(&buf, &info->format, &info->offset);
			info->stride = dxgi_format_size(info->format);
			return buf;
		}

		{
			const xxmi::d3d11::IndexBufferBinding index = state->mContext->mTracker.IndexBuffer();
			buf = index.buffer;
			info->format = index.format;
			info->offset = index.offset;
		}
		if (buf)
			buf->AddRef();
		info->stride = dxgi_format_size(info->format);
		return buf;

	case ResourceCopyTargetType::STREAM_OUTPUT:
		// D3D11 cannot report the offset a target was bound at.
		// An `so` source reads as offset 0 whatever the game set,
		// and `->Region` on one measures from the start of the buffer:
		state->mContext->mTracker.StreamOutputTargets(slot + 1, so_bufs);
		add_ref_slots(so_bufs, slot + 1);
		return take_slot(so_bufs, slot);

	case ResourceCopyTargetType::RENDER_TARGET:
		state->mContext->mTracker.RenderTargets(slot + 1, render_view);
		add_ref_slots(render_view, slot + 1);
		return resource_from_view(take_slot(render_view, slot), info);

	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		depth_view = state->mContext->mTracker.DepthStencil();
		if (depth_view)
			depth_view->AddRef();

		// Depth buffers can't be buffers
		return resource_from_view(depth_view, info);

	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		GetUnorderedAccessViewsBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &unordered_view);
		return resource_from_view(unordered_view, info);

	case ResourceCopyTargetType::CUSTOM_RESOURCE:
		{
			CustomResource* custom_resource = resolved_custom ? resolved_custom : GetCustomResource(state);

			if (!custom_resource)
				return nullptr;

			info->custom_source = custom_resource;

			custom_resource->expire(mOrigDevice1, mOrigContext1);

			if (dst)
				bind_flags = dst->BindFlags(state, &misc_flags);

			custom_resource->Substantiate(mOrigDevice1, bind_flags, misc_flags);

			info->stride = custom_resource->stride;
			info->offset = custom_resource->offset;
			info->format = custom_resource->format;
			info->size = custom_resource->buf_size;
			info->uav_counter = custom_resource->uav_counter;

			if (custom_resource->is_null) {
				// Optimisation to allow the resource to be set to null without throwing away the cache,
				// so we don't endlessly create & destroy temporary resources.
				info->view = nullptr;
				return nullptr;
			}

			return share_resource(custom_resource->resource, custom_resource->view, info);
		}

	case ResourceCopyTargetType::INI_PARAMS:
		return share_resource(mDevice->mIniTexture, mDevice->mIniResourceView, info);

	case ResourceCopyTargetType::CURSOR_MASK:
		UpdateCursorResources(state);
		return share_resource(state->cursor_mask_tex, state->cursor_mask_view, info);

	case ResourceCopyTargetType::CURSOR_COLOR:
		UpdateCursorResources(state);
		return share_resource(state->cursor_color_tex, state->cursor_color_view, info);

	case ResourceCopyTargetType::THIS_RESOURCE:
		if (state->this_target)
			return state->this_target->GetResource(state, info);

		if (state->resource)
			return share_resource(*state->resource, state->view, info);

		COMMAND_LIST_LOG(state, "  \"this\"  is not valid in this context\n");
		return nullptr;

	case ResourceCopyTargetType::SWAP_CHAIN:
		{
			xxmi::d3d11::D3D11SwapChain *swapchain = mDevice->GetSwapChain();
			if (swapchain)
				swapchain->GetOrigSwapChain1()->GetBuffer(0, __uuidof(ID3D11Resource), reinterpret_cast<void**>(&res));
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to swap chain\n");
		}
		return res;

	case ResourceCopyTargetType::REAL_SWAP_CHAIN:
		{
			xxmi::d3d11::D3D11SwapChain *swapchain = mDevice->GetSwapChain();
			if (swapchain)
				swapchain->GetOrigSwapChain1()->GetBuffer(0, __uuidof(ID3D11Resource), reinterpret_cast<void**>(&res));
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to real swap chain\n");
		}
		return res;

	case ResourceCopyTargetType::FAKE_SWAP_CHAIN:
		{
			xxmi::d3d11::D3D11SwapChain *swapchain = mDevice->GetSwapChain();
			if (swapchain)
				swapchain->GetBuffer(0, __uuidof(ID3D11Resource), reinterpret_cast<void**>(&res));
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to fake swap chain\n");
		}
		return res;
	}

	return nullptr;
}

// Binds one stream output slot, which means rebinding all four:
// the offset the shader starts writing at goes with the buffer.
static void set_stream_output_slot(D3D11StateTracker &tracker, const unsigned slot, ID3D11Buffer *buf, const UINT offset)
{
	ID3D11Buffer *so_bufs[D3D11_SO_STREAM_COUNT];
	UINT so_offsets[D3D11_SO_STREAM_COUNT] = {};

	tracker.StreamOutputTargets(D3D11_SO_STREAM_COUNT, so_bufs);
	add_ref_slots(so_bufs, D3D11_SO_STREAM_COUNT);
	if (so_bufs[slot])
		so_bufs[slot]->Release();
	so_bufs[slot] = buf;

	// An offset has the shader write into part of the buffer,
	// not from the start of it,
	// so a draw call can re-skin one object out of a shared mesh:
	//   so0 = ref ResourceFoo->Region($start * $stride, $count * $stride)
	//
	// SOGetTargets() does not report where the other slots were bound,
	// so they are rebound at (UINT)-1, which D3D11 reads as "append":
	// the stage carries on after whatever it last wrote,
	// instead of starting over and overwriting what is there.
	std::fill_n(so_offsets, D3D11_SO_STREAM_COUNT, static_cast<UINT>(-1));
	so_offsets[slot] = offset;
	tracker.Context()->SOSetTargets(D3D11_SO_STREAM_COUNT, so_bufs, so_offsets);
	tracker.RecordStreamOutputTargets(D3D11_SO_STREAM_COUNT, so_bufs);
	release_slots(so_bufs, D3D11_SO_STREAM_COUNT, slot);
}

// Keeps the pixel shader UAVs, which share the slots of the render targets:
// each target slot counted here unbinds the UAV in it, so the empty slots at the end are left out.
static void set_output_targets(D3D11StateTracker &tracker,
		ID3D11RenderTargetView *const (&render_view)[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT], ID3D11DepthStencilView *depth_view)
{
	UINT num_rtvs = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
	while (num_rtvs && !render_view[num_rtvs - 1])
		num_rtvs--;

	tracker.Context()->OMSetRenderTargetsAndUnorderedAccessViews(num_rtvs, render_view, depth_view,
			num_rtvs, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
	tracker.RecordRenderTargetsAndUavs(num_rtvs, render_view, depth_view,
			num_rtvs, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr);
}

// Binds one render target slot.
// D3D11 sets the whole array and the depth target in one call,
// so the rest is read back to be put straight back.
static void set_render_target_slot(D3D11StateTracker &tracker, const unsigned slot, ID3D11RenderTargetView *rtv)
{
	ID3D11RenderTargetView *render_view[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
	ID3D11DepthStencilView *depth_view = tracker.DepthStencil();

	tracker.RenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view);
	add_ref_slots(render_view, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
	if (depth_view)
		depth_view->AddRef();

	if (render_view[slot])
		render_view[slot]->Release();
	render_view[slot] = rtv;

	set_output_targets(tracker, render_view, depth_view);

	release_slots(render_view, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, slot);
	if (depth_view)
		depth_view->Release();
}

// The other half of the same call:
// the depth target, with the render targets read back and put straight back.
static void set_depth_target(D3D11StateTracker &tracker, ID3D11DepthStencilView *dsv)
{
	ID3D11RenderTargetView *render_view[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];

	tracker.RenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view);
	add_ref_slots(render_view, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);

	set_output_targets(tracker, render_view, dsv);

	// Only the depth view was replaced, and it is the caller's,
	// so no slot of this array is kept:
	release_slots(render_view, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
}

// A custom resource destination is also the cache a copy keeps its resource in,
// so what is stored here is what the next run binds, metadata included.
void ResourceCopyTarget::StoreInCustomResource(CommandListState *state, const ResourceCopyInfo &binding)
{
	CustomResource *custom_resource = GetCustomResource(state, true);

	custom_resource->stride = binding.stride;
	custom_resource->offset = binding.offset;
	custom_resource->format = binding.format;
	custom_resource->buf_size = binding.size;

	if (binding.resource == nullptr && binding.view == nullptr) {
		// Keep the cached resource when the binding is cleared so it can be reused.
		custom_resource->is_null = true;
		return;
	}
	custom_resource->is_null = false;

	// If we are passed our own resource
	// (might happen if the resource is used directly in the run() function,
	// or if someone assigned a resource to itself),
	// don't needlessly AddRef() and Release(), and definitely don't Release() before AddRef()
	if (custom_resource->view != binding.view) {
		if (custom_resource->view)
			custom_resource->view->Release();
		custom_resource->view = binding.view;
		if (custom_resource->view)
			custom_resource->view->AddRef();
	}

	if (custom_resource->resource != binding.resource) {
		if (custom_resource->resource)
			custom_resource->resource->Release();
		custom_resource->resource = binding.resource;
		// Which device created it, for expire() to compare against:
		custom_resource->device = state->mOrigDevice1;
		if (custom_resource->resource)
			custom_resource->resource->AddRef();
	}
}

bool ResourceCopyTarget::IsReadOnlyThis(const CommandListState *state) const
{
	if (spec.type != ResourceCopyTargetType::THIS_RESOURCE)
		return false;

	if (state->this_target)
		return state->this_target->spec.game_binding;

	// Only a clear call sets a view, and that call clears its own view whatever "this" becomes:
	return state->view != nullptr;
}

static bool is_output(const ResourceCopyTargetType type)
{
	switch (type) {
	case ResourceCopyTargetType::STREAM_OUTPUT:
	case ResourceCopyTargetType::RENDER_TARGET:
	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		return true;
	default:
		return false;
	}
}

// Every script write to a slot of the pipeline passes here first.
static void save_compute_slots(CommandListState *state, const ResourceTargetSpec &spec, const unsigned first, const unsigned count)
{
	if (!state->saved_compute_slots)
		return;

	if (spec.shader_type == L'c')
		state->saved_compute_slots->Save(spec.type, first, count);
	else if (is_output(spec.type))
		state->saved_compute_slots->SaveBeforeOutputBind(spec.type);
}

void ResourceCopyTarget::SetResource(CommandListState *state, const ResourceCopyInfo &binding)
{
	ID3D11DeviceContext1 *mOrigContext1 = state->mOrigContext1;

	// Whatever a resolve made earlier in this run says about a slot, it no longer says it after this.
	// Also on the way in, since ResolveSlot() and the custom resource lookup below evaluate expressions of their own,
	// and one of them could resolve a slot or pool that the copy before this has just replaced:
	const InvalidateResolvedAround invalidate(state);

	ID3D11Buffer *buf = nullptr;
	ID3D11ShaderResourceView *resource_view = nullptr;
	ID3D11UnorderedAccessView *unordered_view = nullptr;
	// The vertex buffer and constant buffer region calls take these by address,
	// so they need somewhere of their own to live:
	UINT vb_stride = 0, vb_offset = 0;
	UINT cb_first = 0, cb_count = 0;

	// Shadows the member for the dynamic slot case (ps-t[$i]):
	const unsigned slot = ResolveSlot(state);
	if (slot == UINT_MAX)
		return;

	save_compute_slots(state, spec, slot, 1);

	switch(spec.type) {
	case ResourceCopyTargetType::CONSTANT_BUFFER:

		buf = static_cast<ID3D11Buffer*>(binding.resource);

		if (!binding.size) {
			if (binding.offset > 0)
				LogOverlayW(LOG_DIRE, L"BUG: SetResource called with offset=%d but buf_size=0 for CONSTANT_BUFFER, falling back to plugging the entire buffer\n", binding.offset);
			if (state->mContext->mPendingBinds.RecordConstantBuffer(spec.shader_type, slot, buf, false, 0, 0))
				return;
			FlushD3D11ScriptSlots(state);
			SetConstantBuffersBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &buf);
			return;
		}

		// Derive FirstConstant from data offset in bytes, where each constant is 16 bytes long (4 * 32-bit components).
		// FirstConstant specifies index of the first constant of CB region that is currently visible to shaders (bound via VSSetConstantBuffers1).
		cb_first = binding.offset / 16;
		// Derive NumConstants from data size in bytes, where each constant is 16 bytes long (4 * 32-bit components).
		// NumConstants define length of CB region in constants that is currently visible to shaders (bound via VSSetConstantBuffers1).
		cb_count = binding.size / 16;

		if (state->mContext->mPendingBinds.RecordConstantBuffer(spec.shader_type, slot, buf, true, cb_first, cb_count))
			return;
		FlushD3D11ScriptSlots(state);
		SetConstantBufferRegionsBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &buf, &cb_first, &cb_count);
		return;

	case ResourceCopyTargetType::SHADER_RESOURCE:
		resource_view = static_cast<ID3D11ShaderResourceView*>(binding.view);
		if (state->mContext->mPendingBinds.RecordShaderResource(spec.shader_type, slot, resource_view))
			break;
		FlushD3D11ScriptSlots(state);
		SetShaderResourcesBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &resource_view);
		break;

	// TODO: case ResourceCopyTargetType::SAMPLER: // Not an ID3D11Resource, need to think about this one
	// TODO: 	break;

	case ResourceCopyTargetType::VERTEX_BUFFER:
		buf = static_cast<ID3D11Buffer*>(binding.resource);
		vb_stride = binding.stride;
		vb_offset = binding.offset;
		mOrigContext1->IASetVertexBuffers(slot, 1, &buf, &vb_stride, &vb_offset);
		state->mContext->mTracker.RecordVertexBuffers(slot, 1, &buf, &vb_stride, &vb_offset);
		break;

	case ResourceCopyTargetType::INDEX_BUFFER:
		buf = static_cast<ID3D11Buffer*>(binding.resource);
		mOrigContext1->IASetIndexBuffer(buf, binding.format, binding.offset);
		state->mContext->mTracker.RecordIndexBuffer(buf, binding.format, binding.offset);
		break;

	// D3D11 unbinds the views of a resource that becomes an output, so the recorded ones have to be bound first:
	case ResourceCopyTargetType::STREAM_OUTPUT:
		FlushD3D11ScriptSlots(state);
		set_stream_output_slot(state->mContext->mTracker, slot, static_cast<ID3D11Buffer*>(binding.resource), binding.offset);
		break;

	case ResourceCopyTargetType::RENDER_TARGET:
		FlushD3D11ScriptSlots(state);
		set_render_target_slot(state->mContext->mTracker, slot, static_cast<ID3D11RenderTargetView*>(binding.view));
		break;

	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		FlushD3D11ScriptSlots(state);
		set_depth_target(state->mContext->mTracker, static_cast<ID3D11DepthStencilView*>(binding.view));
		break;

	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		FlushD3D11ScriptSlots(state);
		unordered_view = static_cast<ID3D11UnorderedAccessView*>(binding.view);
		SetUnorderedAccessViewsBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &unordered_view, &binding.uav_counter);
		break;

	case ResourceCopyTargetType::CUSTOM_RESOURCE:
		StoreInCustomResource(state, binding);
		break;

	case ResourceCopyTargetType::THIS_RESOURCE:
		if (IsReadOnlyThis(state)) {
			COMMAND_LIST_LOG(state, "  \"this\" is read-only here\n");
			return;
		}

		if (state->this_target)
			return state->this_target->SetResource(state, binding);

		// The slot owns one reference, which the caller of the run releases:
		if (state->resource) {
			if (binding.resource)
				binding.resource->AddRef();
			if (*state->resource)
				(*state->resource)->Release();
			*state->resource = binding.resource;
			break;
		}

		COMMAND_LIST_LOG(state, "  \"this\" target cannot be set outside of a checktextureoverride or indirect draw call context\n");
		break;

	case ResourceCopyTargetType::INI_PARAMS:
	case ResourceCopyTargetType::SWAP_CHAIN:
	case ResourceCopyTargetType::FAKE_SWAP_CHAIN:
	case ResourceCopyTargetType::CPU:
		// Only way we could "set" a resource to the (fake) back buffer is by copying to it.
		// Might implement overwrites later,
		// but no pressing need. To write something to the back buffer, assign it as a render target instead.
		//
		// We can't set values on the CPU directly from here, since the values won't have finished transferring yet.
		// These will be set from elsewhere.
		break;
	}
}

D3D11_BIND_FLAG ResourceCopyTarget::BindFlags(CommandListState *state, D3D11_RESOURCE_MISC_FLAG *misc_flags)
{
	switch(spec.type) {
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return D3D11_BIND_CONSTANT_BUFFER;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return D3D11_BIND_SHADER_RESOURCE;
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return D3D11_BIND_VERTEX_BUFFER;
		case ResourceCopyTargetType::INDEX_BUFFER:
			return D3D11_BIND_INDEX_BUFFER;
		case ResourceCopyTargetType::STREAM_OUTPUT:
			return D3D11_BIND_STREAM_OUTPUT;
		case ResourceCopyTargetType::RENDER_TARGET:
			return D3D11_BIND_RENDER_TARGET;
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
			return D3D11_BIND_DEPTH_STENCIL;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return D3D11_BIND_UNORDERED_ACCESS;
		case ResourceCopyTargetType::CUSTOM_RESOURCE:
		case ResourceCopyTargetType::POOL:
		{
			// Look the pool's template up instead of resolving an element (passing no state):
			// every element's flags come from the template,
			// since PropagateFlags updates both and InitializeResource copies the template's metadata.
			// This is called from GetResource() to substantiate the *source* of a copy,
			// before unless_null has had a chance to cancel it,
			// and resolving an element postpones its expiration and can lazily create its resource.
			// A statically indexed element is still returned directly.
			const CustomResource* custom_resource = GetCustomResource(nullptr);
			if (misc_flags)
				*misc_flags = custom_resource->misc_flags;
			return custom_resource->bind_flags;
		}
		case ResourceCopyTargetType::THIS_RESOURCE:
			if (state) {
				if (state->this_target)
					return state->this_target->BindFlags(state);

				if (state->call_info && state->call_info->indirect_buffer) {
					if (misc_flags)
						*misc_flags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
					// No bind flags required, but a common scenario would be copying from a resource with D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS that will need to be cleared out if we have neither SRV or UAV set,
					// which is handled in RecreateCompatibleBuffer()
					return static_cast<D3D11_BIND_FLAG>(0);
				}
			}
			// Bind flags are unknown since this cannot be resolved until runtime:
			return static_cast<D3D11_BIND_FLAG>(0);
		case ResourceCopyTargetType::INI_PARAMS:
		case ResourceCopyTargetType::SWAP_CHAIN:
		case ResourceCopyTargetType::CPU:
			// N/A since swap chain can't be set as a destination
			return static_cast<D3D11_BIND_FLAG>(0);
	}

	// Shouldn't happen. No return value makes sense, so raise an exception
	throw(std::range_error("Bad 3DMigoto ResourceCopyTarget"));
}

void ResourceCopyTarget::FindTextureOverrides(CommandListState *state, bool *resource_found, TextureOverrideMatches *matches)
{
	ResolvedResourceRead resolved(*this, state);

	if (resource_found)
		*resource_found = !!resolved->info.resource;

	if (resolved->info.resource)
		MatchTextureOverrides(state, resolved->info, matches);
}

// Whether the fetch of the current slots is needed to keep the ones whose source may still be loading.
// Cheap and free of side effects, so that pools without a file take the old path untouched.
static bool may_keep_pending_slots(const ResourceCopyTarget &src, const CustomResource *single_source, const int pool_first, const unsigned count)
{
	if (!G->resources.async_resource_load || !src.custom_resource_pool)
		return false;

	if (src.spec.type == ResourceCopyTargetType::POOL)
		return src.custom_resource_pool->MayHavePendingFile(pool_first, count);

	return single_source && !single_source->ini_desc.filename.empty() && !single_source->substantiated;
}

// Everything bound to a slot range, in the form the XXGet/XXSet calls take it.
// A range is either cb slots or t/u slots,
// never both, and there are far fewer cb slots than resource slots, so only one of the two arrays is in use:
struct SlotRangeBindings {
	const bool is_cb;
	ID3D11View *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
	ID3D11Buffer *buffers[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	UINT cb_offsets[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	UINT cb_sizes[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	// Indexed like views, which is the range's index and not the UAV slot:
	UINT uav_counters[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];

	explicit SlotRangeBindings(const bool is_cb) : is_cb(is_cb)
	{
		std::fill_n(uav_counters, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, xxmi::UAV_COUNT_KEEP);
	}
	SlotRangeBindings(const SlotRangeBindings&) = delete;
	SlotRangeBindings& operator=(const SlotRangeBindings&) = delete;

	// Every view and buffer in here holds a reference:
	~SlotRangeBindings()
	{
		for (ID3D11View *view : views) {
			if (view)
				view->Release();
		}
		for (ID3D11Buffer *buffer : buffers) {
			if (buffer)
				buffer->Release();
		}
	}

	// Leaves the slot at index unbound:
	void Release(unsigned index)
	{
		if (is_cb) {
			if (buffers[index])
				buffers[index]->Release();
			buffers[index] = nullptr;
			cb_offsets[index] = cb_sizes[index] = 0;
		} else {
			if (views[index])
				views[index]->Release();
			views[index] = nullptr;
			uav_counters[index] = xxmi::UAV_COUNT_KEEP;
		}
	}

	// Binds what a deferred single slot operation produced,
	// taking over the reference this range uses and dropping the other:
	void Take(unsigned index, DeferredBinding &binding)
	{
		Release(index);

		if (is_cb) {
			buffers[index] = static_cast<ID3D11Buffer*>(binding.resource);
			cb_offsets[index] = binding.offset;
			cb_sizes[index] = binding.size;

			if (binding.view)
				binding.view->Release();
		} else {
			views[index] = binding.view;
			uav_counters[index] = binding.uav_counter;

			if (binding.resource)
				binding.resource->Release();
		}
	}

	// The slot's contents as a copy from it needs them,
	// matching what GetResource() hands a single slot operation. AddRef'd, may be nullptr:
	ID3D11Resource* Resource(unsigned index) const
	{
		ID3D11Resource *resource = nullptr;

		if (is_cb) {
			resource = buffers[index];
			if (resource)
				resource->AddRef();
		} else if (views[index]) {
			views[index]->GetResource(&resource);
		}

		return resource;
	}
	ID3D11View* View(const unsigned index) const { return is_cb ? nullptr : views[index]; }
	UINT Offset(unsigned index) const { return is_cb ? cb_offsets[index] : 0; }
	UINT Size(unsigned index) const { return is_cb ? cb_sizes[index] : 0; }
};

// Whole-range pipeline access for the slot types that support ranges.
// Returned views/buffers are AddRef'd like the single slot GetResource().
static void GetSlotRange(CommandListState *state, const ResourceCopyTarget &target, unsigned first, unsigned count, SlotRangeBindings &bindings)
{
	D3D11StateTracker &tracker = state->mContext->mTracker;

	switch (target.spec.type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		read_shader_resources(state, target.spec, first, count, reinterpret_cast<ID3D11ShaderResourceView**>(bindings.views));
		break;
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		GetUnorderedAccessViewsBatch(tracker, target.spec.shader_type, first, count, reinterpret_cast<ID3D11UnorderedAccessView**>(bindings.views));
		break;
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		read_constant_buffers(state, target.spec, first, count, bindings.buffers, bindings.cb_offsets, bindings.cb_sizes);
		break;
	}
}

void set_constant_buffer_windows(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11Buffer *const *buffers, const UINT *offsets, const UINT *sizes)
{
	UINT cb_first[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
	UINT cb_counts[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
	bool cb_regions = false;

	// Same split as SetResource(): a region of a buffer needs XXSetConstantBuffers1,
	// and its windows are per slot, so one region sends every slot through it.
	// Without one the plain call stays, since a driver may refuse constant buffer offsetting.
	for (unsigned i = 0; i < count; i++) {
		if (sizes[i]) {
			// Bytes -> constants of 16 bytes each, as in SetResource():
			cb_first[i] = offsets[i] / 16;
			cb_counts[i] = sizes[i] / 16;
			cb_regions = true;
		} else {
			// No region: the widest window there is,
			// which the runtime intersects with the buffer to bind all of it.
			cb_first[i] = 0;
			cb_counts[i] = D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT;
		}
	}

	if (cb_regions)
		SetConstantBufferRegionsBatch(tracker, shader_type, first, count, buffers, cb_first, cb_counts);
	else
		SetConstantBuffersBatch(tracker, shader_type, first, count, buffers);
}

static void SetSlotRange(CommandListState *state, const ResourceCopyTarget &target, unsigned first, unsigned count, const SlotRangeBindings &bindings)
{
	D3D11StateTracker &tracker = state->mContext->mTracker;

	// An older pending bind must not be made after this one, over what it binds:
	FlushD3D11ScriptSlots(state);

	// As in SetResource(): a resolve describes what was bound before this.
	invalidate_resolved_resources(state);

	save_compute_slots(state, target.spec, first, count);

	switch (target.spec.type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		SetShaderResourcesBatch(tracker, target.spec.shader_type, first, count, reinterpret_cast<ID3D11ShaderResourceView *const *>(bindings.views));
		break;
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		SetUnorderedAccessViewsBatch(tracker, target.spec.shader_type, first, count,
				reinterpret_cast<ID3D11UnorderedAccessView *const *>(bindings.views), bindings.uav_counters);
		break;
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		set_constant_buffer_windows(tracker, target.spec.shader_type, first, count, bindings.buffers, bindings.cb_offsets, bindings.cb_sizes);
		break;
	}
}

SlotRangeCopyOperation::~SlotRangeCopyOperation()
{
	for (ID3D11View *view : cached_views) {
		if (view)
			view->Release();
	}
}

bool SlotRangeCopyOperation::optimise(xxmi::d3d11::D3D11Device *device)
{
	bool ret = false;
	for (const ResourceCopyTarget *target : { &src, &dst }) {
		if (target->range_start)
			ret = optimise_command_list_expression(*target->range_start) || ret;
		if (target->range_end)
			ret = optimise_command_list_expression(*target->range_end) || ret;
	}
	return ret;
}

// View of the slot's type for resource, AddRef'd.
// Prefers the source's own view when it is already of that type
// (e.g. the SRV saved from this very slot), otherwise creates one and caches it per slot.
ID3D11View* SlotRangeCopyOperation::ViewForSlot(CommandListState *state, unsigned index, ID3D11Resource *resource, ResourceCopyInfo src_info)
{
	ID3D11View *src_view = src_info.view;

	if (src_view && ViewMatchesResource(src_view, resource)) {
		REFIID iid = dst.spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW
			? __uuidof(ID3D11UnorderedAccessView) : __uuidof(ID3D11ShaderResourceView);
		void *typed = nullptr;
		if (SUCCEEDED(src_view->QueryInterface(iid, &typed)))
			return static_cast<ID3D11View*>(typed);
	}

	if (cached_views.size() <= index)
		cached_views.resize(index + 1, nullptr);

	if (cached_views[index]) {
		if (ViewMatchesResource(cached_views[index], resource)) {
			cached_views[index]->AddRef();
			return cached_views[index];
		}
		cached_views[index]->Release();
		cached_views[index] = nullptr;
	}

	// A buffer loaded from a file has no view yet,
	// so its format and stride come from the custom resource:
	FillInMissingInfo(ResourceCopyTargetType::CUSTOM_RESOURCE, resource, &src_info);
	ID3D11View *view = CreateCompatibleView(&dst, resource, state, src_info, options);
	if (view) {
		cached_views[index] = view;
		view->AddRef();
	}
	return view;
}

// Per slot ResourceCopyOperation for anything the plain ref path can't do (copy, resolve_msaa, raw,
// ...). Created on first use; the fixed slot side is set up here, the custom resource side is set per run.
ResourceCopyOperation* SlotRangeCopyOperation::SlotOp(unsigned index, unsigned slot)
{
	const bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;

	if (slot_ops.size() <= index)
		slot_ops.resize(index + 1);

	if (!slot_ops[index]) {
		auto op = std::make_unique<ResourceCopyOperation>();
		ResourceCopyTarget &op_slot = bind ? op->dst : op->src;
		ResourceCopyTarget &op_resource = bind ? op->src : op->dst;
		const ResourceCopyTarget &range = bind ? dst : src;

		op_slot.spec.type = range.spec.type;
		op_slot.spec.shader_type = range.spec.shader_type;
		op_slot.spec.max_slot = range.spec.max_slot;
		op_slot.spec.game_binding = range.spec.game_binding;
		op_resource.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
		op->options = options;
		op->ini_line = ini_line;
		slot_ops[index] = std::move(op);
	}

	(bind ? slot_ops[index]->dst : slot_ops[index]->src).spec.slot = slot;
	return slot_ops[index].get();
}

bool SlotRangeCopyOperation::UsesSlotOps() const
{
	static const int plain_ref = static_cast<int>(ResourceCopyOptions::REFERENCE)
		| static_cast<int>(ResourceCopyOptions::UNLESS_NULL)
		| static_cast<int>(ResourceCopyOptions::NO_VIEW_CACHE);
	return (static_cast<int>(options) & ~plain_ref) && src.spec.type != ResourceCopyTargetType::EMPTY;
}

// "copy" or "ref" for the frame analysis log:
const char* copy_type_name(const ResourceCopyOptions options)
{
	return (options & ResourceCopyOptions::COPY_MASK) ? "copy" : "ref";
}

// Runs a regular single slot operation for one slot of the range,
// and takes the binding it would have made for SetSlotRange to apply with the rest.
void SlotRangeCopyOperation::BindSlotOp(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source)
{
	ResourceCopyOperation *op = SlotOp(index, slot);
	ResourceCopyInfo src_info;
	DeferredBinding binding;

	SLOT_RANGE_LOG(state, "  %s = %s %S\n", slot_log_name(dst, slot).c_str(), copy_type_name(options), source ? source->name.c_str() : L"null");

	op->src.SetCustomResource(source);
	op->deferred = &binding;
	// Same as ResourceCopyOperation::run() without the log line;
	// its own lines are nested under the one above:
	src_info.resource = op->src.GetResource(state, &src_info, (options & ResourceCopyOptions::REFERENCE) ? &op->dst : nullptr);

	// The slot keeps what it was bound to, as for unless_null:
	if (src.custom_resource_pool && pool_source_pending(source)) {
		SLOT_RANGE_LOG(state, "    source is still loading, keeping current binding\n");
		op->deferred = nullptr;
		release_source_info(src_info);
		return;
	}

	state->extra_indent += 2;
	op->CopyResourceToResource(state, src_info);
	state->extra_indent -= 2;
	op->deferred = nullptr;
	release_source_info(src_info);

	// Nothing assigned means unless_null found a null source and the slot keeps whatever it was bound to:
	if (binding.assigned)
		bindings.Take(index, binding);
}

// Binds the source resource itself, through a view of the slot's type where the slot takes one.
void SlotRangeCopyOperation::BindSlotRef(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source)
{
	ID3D11Resource *resource = nullptr;
	ResourceCopyInfo element_info;

	if (source) {
		ResourceCopyTarget element;
		element.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
		element.SetCustomResource(source);
		resource = element.GetResource(state, &element_info, &dst);
	}

	// A source still loading keeps the slot's binding, as unless_null does:
	const bool keep_binding = (options & ResourceCopyOptions::UNLESS_NULL)
		|| (src.custom_resource_pool && pool_source_pending(source));

	if (!resource) {
		if (src.spec.type == ResourceCopyTargetType::EMPTY)
			SLOT_RANGE_LOG(state, "  %s = null\n", slot_log_name(dst, slot).c_str());
		else
			SLOT_RANGE_LOG(state, "  %s = %s %S: source is NULL%s\n", slot_log_name(dst, slot).c_str(), copy_type_name(options),
				source ? source->name.c_str() : L"null", keep_binding ? ", keeping current binding" : "");
		if (!keep_binding)
			bindings.Release(index);
		return;
	}

	SLOT_RANGE_LOG(state, "  %s = ref %S\n", slot_log_name(dst, slot).c_str(), source->name.c_str());

	// Same accounting as a single-slot "ref" copy (CopyResourceToResource):
	Profiling::resource_reference_copies++;

	bindings.Release(index);
	if (bindings.is_cb) {
		element_info.resource = resource;
		const xxmi::ConstantBufferWindow window = constant_buffer_window(element_info);

		bindings.buffers[index] = static_cast<ID3D11Buffer*>(resource); // takes the GetResource() reference
		bindings.cb_offsets[index] = window.offset;
		bindings.cb_sizes[index] = window.size;
	} else {
		bindings.views[index] = ViewForSlot(state, index, resource, element_info);
		bindings.uav_counters[index] = element_info.uav_counter;
		resource->Release();
	}

	if (element_info.view)
		element_info.view->Release();
}

void SlotRangeCopyOperation::RunBind(CommandListState *state, unsigned first, unsigned count, int pool_first)
{
	SlotRangeBindings bindings(dst.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER);
	const bool use_slot_ops = UsesSlotOps();

	// A single custom resource (ResourceFoo or PoolFoo[$i]) goes to every slot:
	CustomResource *single_source = nullptr;
	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE)
		single_source = src.GetCustomResource(state);

	// Slots kept for a pending source need the fetch too, so the source is resolved before it:
	if ((options & ResourceCopyOptions::UNLESS_NULL) || may_keep_pending_slots(src, single_source, pool_first, count))
		GetSlotRange(state, dst, first, count, bindings);

	for (unsigned i = 0; i < count; i++) {
		CustomResource *source = src.spec.type == ResourceCopyTargetType::POOL
			? pool_element(src.custom_resource_pool, pool_first, i, false) : single_source;

		if (use_slot_ops)
			BindSlotOp(state, bindings, i, first + i, source);
		else
			BindSlotRef(state, bindings, i, first + i, source);
	}

	SetSlotRange(state, dst, first, count, bindings);

	if (options & ResourceCopyOptions::NO_VIEW_CACHE) {
		for (ID3D11View *&view : cached_views) {
			if (view) view->Release();
			view = nullptr;
		}
	}
}

// Hands one slot's contents to a regular single slot operation,
// which is what ResourceCopyOperation::run() does for a slot source.
void SlotRangeCopyOperation::FetchSlotOp(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource)
{
	ResourceCopyOperation *op = SlotOp(index, slot);

	SLOT_RANGE_LOG(state, "  %S = %s %s\n", element->name.c_str(), copy_type_name(options), slot_log_name(src, slot).c_str());

	ResourceCopyInfo src_info(resource, bindings.View(index));
	src_info.offset = bindings.Offset(index);
	src_info.size = bindings.Size(index);

	op->dst.SetCustomResource(element);
	// Its own lines are nested under the one above:
	state->extra_indent += 2;
	op->CopyResourceToResource(state, src_info);
	state->extra_indent -= 2;
}

// The setup a single slot "ref" gives its custom resource.
// False means the element must be left as it is.
static bool prepare_slot_ref(CommandListState *state, const ResourceCopyTargetType type, CustomResource *element, ResourceCopyInfo *binding)
{
	const UINT source_stride = stride_of_source(type, *binding);

	if (!ResourceCopyOperation::PrepareCustomDestination(state, element, binding))
		return false;

	element->source_stride = source_stride;

	// The element stores the bound window, where 0 is all of the buffer,
	// while its hash data needs the size in bytes:
	const UINT bound_size = binding->size;
	FillInMissingInfo(type, binding->resource, binding);
	ResourceCopyOperation::SetRefHandleInfo(element, *binding, binding->size);
	binding->size = bound_size;

	return true;
}

// Stores one slot's contents in the pool element,
// as "PoolFoo[n] = ref <slot>" would.
void SlotRangeCopyOperation::FetchSlotRef(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource) const
{
	ResourceCopyTarget target;

	SLOT_RANGE_LOG(state, "  %S = ref %s%s\n", element->name.c_str(), slot_log_name(src, slot).c_str(), resource ? "" : ": source is NULL");

	ResourceCopyInfo binding(resource, bindings.View(index));
	binding.offset = bindings.Offset(index);
	binding.size = bindings.Size(index);

	if (resource) {
		if (!prepare_slot_ref(state, src.spec.type, element, &binding))
			return;

		// Same accounting as a single-slot "ref" copy (CopyResourceToResource):
		Profiling::resource_reference_copies++;
	}

	target.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	target.SetCustomResource(element);
	target.SetResource(state, binding);
}

void SlotRangeCopyOperation::RunFetch(CommandListState *state, unsigned first, unsigned count, int pool_first)
{
	SlotRangeBindings bindings(src.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER);
	const bool use_slot_ops = UsesSlotOps();

	GetSlotRange(state, src, first, count, bindings);

	for (unsigned i = 0; i < count; i++) {
		ID3D11Resource *resource = bindings.Resource(i);

		// unless_null must leave the element exactly as it was, so bail before resolving it:
		// the lookup below is an assignment,
		// which postpones the element's expiration and can lazily create its resource even though nothing is written to it.
		if (!resource && (options & ResourceCopyOptions::UNLESS_NULL)) {
			SLOT_RANGE_LOG(state, "  %S[%d] = %s %s: source is NULL, keeping current resource\n",
				dst.custom_resource_pool->name.c_str(), pool_first + static_cast<int>(i), copy_type_name(options), slot_log_name(src, first + i).c_str());
			continue;
		}

		CustomResource *element = pool_element(dst.custom_resource_pool, pool_first, i, true);

		if (use_slot_ops)
			FetchSlotOp(state, bindings, i, first + i, element, resource);
		else
			FetchSlotRef(state, bindings, i, first + i, element, resource);

		if (resource)
			resource->Release();
	}
}

void SlotRangeCopyOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	const bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;
	ResourceCopyTarget &slots = bind ? dst : src;
	ResourceCopyTarget &other = bind ? src : dst;
	const bool has_pool = other.spec.type == ResourceCopyTargetType::POOL;
	int slot_first = 0, pool_first = 0;
	unsigned count = 0, pool_count = 0;

	if (!slots.ResolveRange(state, &slot_first, &count))
		return;

	if (has_pool) {
		if (!other.ResolveRange(state, &pool_first, &pool_count))
			return;
		if (pool_count != count) {
			LogOverlayW(LOG_WARNING, L"Slot range and pool range sizes differ (%u vs %u)\n - [%ls]\n", count, pool_count, ini_line.c_str());
			return;
		}
	}

	unsigned first = static_cast<unsigned>(slot_first);

	if (bind)
		RunBind(state, first, count, pool_first);
	else
		RunFetch(state, first, count, pool_first);
}

// Drops every resolve this run has made.
// Called by anything that binds:
// a resolve says what a slot held at the moment it was read,
// so after a bind a cached one would answer for the resource that was there before it.
void invalidate_resolved_resources(CommandListState *state)
{
	for (unsigned i = 0; i < state->resolved_count; i++)
		state->resolved_resources[i].Release();

	state->resolved_count = 0;
}

void FlushPendingBinds(xxmi::d3d11::D3D11Context *context)
{
	if (context->mPendingBinds.Empty())
		return;

	context->mPendingBinds.Flush(context->mTracker, SetShaderResourcesBatch, SetConstantBuffersBatch, SetConstantBufferRegionsBatch);
}

PendingBindsHold::PendingBindsHold(xxmi::d3d11::D3D11Context *context) :
	context(context)
{
	context->mPendingBinds.Hold();
}

// Released before the flush, so that nothing the flush does can find it held.
PendingBindsHold::~PendingBindsHold()
{
	context->mPendingBinds.Unhold();
	FlushPendingBinds(context);
}

// Makes the shader resource and constant buffer binds this run has recorded but not yet sent.
// Called before anything that reads or writes a t or cb slot of the real pipeline,
// and drops the resolves like any other bind does:
// D3D11 unbinds the view of a resource that is also bound as an output.
void FlushD3D11ScriptSlots(CommandListState *state)
{
	if (state->mContext->mPendingBinds.Empty())
		return;

	FlushPendingBinds(state->mContext);
	invalidate_resolved_resources(state);
}

// D3D11 splits most of the pipeline per shader stage,
// as six near-identical methods where one with a stage argument would have done.
// The t, u and cb slot reads and binds go through the wrappers below,
// so that a stage is spelled out once instead of in each caller:
// a single slot passes a count of 1,
// and the slot range batches pass the whole range, hence the names.
//
// A stage with no slots of that kind is rejected at parse time,
// so reaching one here is a bug and is reported as such.

static void LogUnknownShaderType(wchar_t shader_type)
{
	LogOverlay(LOG_DIRE, "BUG: Unknown shader type: \"%C\"\n", shader_type);
}

void GetConstantBuffersBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11Buffer **buffers, UINT *cb_offsets, UINT *cb_sizes)
{
	Stage stage;
	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	tracker.ConstantBuffers(stage, first, count, buffers, cb_offsets, cb_sizes);
	add_ref_slots(buffers, count);
}

void SetConstantBuffersBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11Buffer *const *buffers)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetConstantBuffers(first, count, buffers); break;
		case Stage::HS: context->HSSetConstantBuffers(first, count, buffers); break;
		case Stage::DS: context->DSSetConstantBuffers(first, count, buffers); break;
		case Stage::GS: context->GSSetConstantBuffers(first, count, buffers); break;
		case Stage::PS: context->PSSetConstantBuffers(first, count, buffers); break;
		case Stage::CS: context->CSSetConstantBuffers(first, count, buffers); break;
	}
	tracker.RecordConstantBuffers(stage, first, count, buffers, nullptr, nullptr);

	Profiling::constant_buffer_bind_calls++;
	Profiling::constant_buffer_slots_bound += count;
}

// Binds a window of each buffer rather than all of it, in constants of 16 bytes.
// A driver may refuse to support constant buffer offsetting,
// so this is only used where a region was asked for.
void SetConstantBufferRegionsBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11Buffer *const *buffers, const UINT *cb_first, const UINT *cb_counts)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::HS: context->HSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::DS: context->DSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::GS: context->GSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::PS: context->PSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::CS: context->CSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
	}
	tracker.RecordConstantBuffers(stage, first, count, buffers, cb_first, cb_counts);

	Profiling::constant_buffer_bind_calls++;
	Profiling::constant_buffer_slots_bound += count;
}

void GetShaderResourcesBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11ShaderResourceView **views)
{
	Stage stage;
	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	tracker.ShaderResources(stage, first, count, views);
	add_ref_slots(views, count);
}

void SetShaderResourcesBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11ShaderResourceView *const *views)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetShaderResources(first, count, views); break;
		case Stage::HS: context->HSSetShaderResources(first, count, views); break;
		case Stage::DS: context->DSSetShaderResources(first, count, views); break;
		case Stage::GS: context->GSSetShaderResources(first, count, views); break;
		case Stage::PS: context->PSSetShaderResources(first, count, views); break;
		case Stage::CS: context->CSSetShaderResources(first, count, views); break;
	}
	tracker.RecordShaderResources(stage, first, count, views);

	Profiling::shader_resource_bind_calls++;
	Profiling::shader_resource_slots_bound += count;
}

// Only the pixel and compute stages have UAV slots,
// and the pixel ones are part of the output merger rather than of the stage,
// which is why they come and go with the render targets.
void GetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11UnorderedAccessView **views)
{
	switch (shader_type) {
		case L'c':
			tracker.ComputeUavs(first, count, views);
			break;
		case L'p':
			tracker.OutputMergerUavs(first, count, views);
			break;
		default:
			LogUnknownShaderType(shader_type);
			return;
	}

	add_ref_slots(views, count);
}

void SetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, const wchar_t shader_type, const UINT first, const UINT count,
		ID3D11UnorderedAccessView *const *views, const UINT *initial_counts)
{
	ID3D11DeviceContext1 *context = tracker.Context();

	switch (shader_type) {
		case L'c':
			context->CSSetUnorderedAccessViews(first, count, views, initial_counts);
			tracker.RecordComputeUavs(first, count, views);
			break;
		case L'p':
			// XXX: UNTESTED CODE PATH, unlike the compute shader case above,
			// which is used in practice.
			//
			// Other UAV slots keep their bindings, but render targets do not:
			// with NumRTVs = KEEP, D3D11 still unbinds every render target in a slot >= UAVStartSlot,
			// along with anything sharing a subresource with these views
			// (render target, shader resource, stream output target).
			// Binding ps-u2 therefore drops o2 and above.
			context->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
				nullptr, nullptr, first, count, views, initial_counts);
			tracker.RecordRenderTargetsAndUavs(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
				nullptr, nullptr, first, count, views);
			break;
		default:
			LogUnknownShaderType(shader_type);
			break;
	}
}

static_assert(D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT % 64 == 0, "the dirty masks are whole words");
static_assert(D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT <= 64, "the constant buffer dirty mask is one word");

static const wchar_t STAGE_LETTERS[] = L"vhdgpc";

static int stage_index(wchar_t shader_type)
{
	for (int i = 0; STAGE_LETTERS[i]; i++) {
		if (STAGE_LETTERS[i] == shader_type)
			return i;
	}

	return -1;
}

// An unknown stage letter is left to the caller: it binds the slot on its own,
// and that setter reports the stage (LogUnknownShaderType in CommandList.cpp).
static void log_slot_out_of_range(const wchar_t shader_type, const unsigned slot)
{
	LogOverlay(LOG_DIRE, "BUG: Slots %u..%u of \"%C\" are out of range\n", slot, slot + 1, shader_type);
}

// The buffer's description, or false for anything that is not a buffer a constant buffer slot takes.
// The type is asked before the description:
// the pointer may come from a cast of any resource.
static bool constant_buffer_desc(ID3D11Buffer *buffer, D3D11_BUFFER_DESC *desc)
{
	D3D11_RESOURCE_DIMENSION dimension;
	buffer->GetType(&dimension);
	if (dimension != D3D11_RESOURCE_DIMENSION_BUFFER)
		return false;

	buffer->GetDesc(desc);

	return desc->BindFlags & D3D11_BIND_CONSTANT_BUFFER;
}

xxmi::ConstantBufferWindow constant_buffer_window(const ResourceCopyInfo &info)
{
	D3D11_BUFFER_DESC desc;

	if (!info.resource || !info.size || !constant_buffer_desc(static_cast<ID3D11Buffer*>(info.resource), &desc))
		return {};

	return xxmi::WindowToRebind(info.offset, info.size, desc.ByteWidth, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT);
}

static bool can_share_call(ID3D11Buffer *buffer, const bool region, const UINT first, const UINT count)
{
	if (region && !xxmi::ValidConstantBufferWindow(first, count, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT))
		return false;

	if (!buffer)
		return true;

	D3D11_BUFFER_DESC desc;
	if (!constant_buffer_desc(buffer, &desc))
		return false;

	return !region || static_cast<uint64_t>(first) + count <= desc.ByteWidth / 16;
}

PendingBinds::PendingBinds() :
	pending(false),
	held(0),
	run_depth(0)
{
	for (Stage &stage : stages) {
		for (uint64_t &word : stage.dirty)
			word = 0;
		stage.cb_dirty = 0;
	}
}

PendingBinds::~PendingBinds()
{
	for (Stage &stage : stages)
		ReleaseStage(stage);
}

bool PendingBinds::RecordShaderResource(const wchar_t shader_type, const unsigned slot, ID3D11ShaderResourceView *view)
{
	const int index = stage_index(shader_type);
	if (index < 0)
		return false;

	if (slot >= SLOT_COUNT) {
		log_slot_out_of_range(shader_type, slot);
		return false;
	}

	Stage &stage = stages[index];
	uint64_t &word = stage.dirty[slot / 64];
	const uint64_t bit = 1ull << (slot % 64);

	// The new reference first: the view being replaced may be this very one.
	if (view)
		view->AddRef();

	if ((word & bit) && stage.views[slot])
		stage.views[slot]->Release();

	stage.views[slot] = view;
	word |= bit;
	pending = true;

	return true;
}

bool PendingBinds::RecordConstantBuffer(const wchar_t shader_type, const unsigned slot, ID3D11Buffer *buffer, const bool region, const UINT first, const UINT count)
{
	const int index = stage_index(shader_type);
	if (index < 0)
		return false;

	if (slot >= CB_SLOT_COUNT) {
		log_slot_out_of_range(shader_type, slot);
		return false;
	}

	if (!can_share_call(buffer, region, first, count))
		return false;

	Stage &stage = stages[index];
	const uint64_t bit = 1ull << slot;

	// The new reference first: the buffer being replaced may be this very one.
	if (buffer)
		buffer->AddRef();

	if ((stage.cb_dirty & bit) && stage.cbs[slot].buffer)
		stage.cbs[slot].buffer->Release();

	stage.cbs[slot] = { buffer, first, count, region };
	stage.cb_dirty |= bit;
	pending = true;

	return true;
}

bool PendingBinds::Flush(xxmi::d3d11::D3D11StateTracker &tracker, const Setter setter, const ConstantBufferSetter cb_setter, const ConstantBufferRegionSetter cb_region_setter)
{
	bool bound = false;

	for (unsigned i = 0; i < STAGE_COUNT; i++) {
		if (FlushStage(stages[i], STAGE_LETTERS[i], tracker, setter))
			bound = true;
		if (FlushConstantBuffers(stages[i], STAGE_LETTERS[i], tracker, cb_setter, cb_region_setter))
			bound = true;
		ReleaseStage(stages[i]);
	}

	pending = false;

	return bound;
}

// Clears every dirty slot the mirror knows to hold what the slot would bind, and releases what it held.
// A cleared slot needs no call and splits a run as any clean slot does.
template <typename KnownEqual, typename Release>
static void drop_redundant(const wchar_t shader_type, uint64_t *dirty, const unsigned slot_count, const KnownEqual known_equal, const Release release)
{
	xxmi::d3d11::Stage tracked;
	if (!xxmi::d3d11::StageFromShaderType(shader_type, &tracked))
		return;

	unsigned slot = xxmi::NextDirtySlot(dirty, slot_count, 0, true);

	while (slot < slot_count) {
		if (known_equal(tracked, slot)) {
			dirty[slot / 64] &= ~(1ull << (slot % 64));
			release(slot);
		}

		slot = xxmi::NextDirtySlot(dirty, slot_count, slot + 1, true);
	}
}

// Judged at flush, not at record: an output bind in between marks the mirror unknown, and then the slot must go out.
void PendingBinds::DropRedundantShaderResources(Stage &stage, const wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker)
{
	drop_redundant(shader_type, stage.dirty, SLOT_COUNT,
		[&](const xxmi::d3d11::Stage tracked, const unsigned slot) {
			return tracker.IsShaderResourceBound(tracked, slot, stage.views[slot]);
		},
		[&](const unsigned slot) {
			if (stage.views[slot])
				stage.views[slot]->Release();
		});
}

// As for shader resources; only a bind with a window can be known to match, since the mirror leaves a whole buffer unknown.
void PendingBinds::DropRedundantConstantBuffers(Stage &stage, const wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker)
{
	drop_redundant(shader_type, &stage.cb_dirty, CB_SLOT_COUNT,
		[&](const xxmi::d3d11::Stage tracked, const unsigned slot) {
			const ConstantBuffer &cb = stage.cbs[slot];
			return cb.region && tracker.IsConstantBufferBound(tracked, slot, cb.buffer, cb.first, cb.count);
		},
		[&](const unsigned slot) {
			if (stage.cbs[slot].buffer)
				stage.cbs[slot].buffer->Release();
		});
}

// One call per contiguous run of dirty slots.
// Gaps are never filled in: that would need the slot's current binding,
// and a slot nobody recorded (IniParams at t120 by default) must stay as it is.
bool PendingBinds::FlushStage(Stage &stage, const wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, const Setter setter)
{
	bool bound = false;

	DropRedundantShaderResources(stage, shader_type, tracker);

	unsigned first = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, 0, true);

	while (first < SLOT_COUNT) {
		const unsigned end = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, first, false);

		setter(tracker, shader_type, first, end - first, &stage.views[first]);
		bound = true;

		first = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, end, true);
	}

	return bound;
}

// One call per contiguous run of dirty slots that bind alike.
bool PendingBinds::FlushConstantBuffers(Stage &stage, const wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker,
		const ConstantBufferSetter cb_setter, const ConstantBufferRegionSetter cb_region_setter)
{
	bool bound = false;

	DropRedundantConstantBuffers(stage, shader_type, tracker);

	unsigned first = xxmi::NextDirtySlot(&stage.cb_dirty, CB_SLOT_COUNT, 0, true);

	while (first < CB_SLOT_COUNT) {
		const unsigned end = ConstantBufferRunEnd(stage, first);

		BindConstantBufferRun(stage, shader_type, tracker, first, end, cb_setter, cb_region_setter);
		bound = true;

		first = xxmi::NextDirtySlot(&stage.cb_dirty, CB_SLOT_COUNT, end, true);
	}

	return bound;
}

// Slots bound with and without a window are different calls, so a run ends where that changes.
unsigned PendingBinds::ConstantBufferRunEnd(const Stage &stage, const unsigned first)
{
	unsigned end = first + 1;

	while (end < CB_SLOT_COUNT && (stage.cb_dirty >> end & 1) && stage.cbs[end].region == stage.cbs[first].region)
		end++;

	return end;
}

void PendingBinds::BindConstantBufferRun(const Stage &stage, const wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, const unsigned first, const unsigned end,
		const ConstantBufferSetter cb_setter, const ConstantBufferRegionSetter cb_region_setter)
{
	ID3D11Buffer *buffers[CB_SLOT_COUNT];
	UINT cb_first[CB_SLOT_COUNT];
	UINT cb_counts[CB_SLOT_COUNT];

	for (unsigned slot = first; slot < end; slot++) {
		buffers[slot - first] = stage.cbs[slot].buffer;
		cb_first[slot - first] = stage.cbs[slot].first;
		cb_counts[slot - first] = stage.cbs[slot].count;
	}

	if (stage.cbs[first].region)
		cb_region_setter(tracker, shader_type, first, end - first, buffers, cb_first, cb_counts);
	else
		cb_setter(tracker, shader_type, first, end - first, buffers);
}

// The masks are cleared before the references go,
// so a release that ends up back here finds nothing left to release.
void PendingBinds::ReleaseStage(Stage &stage)
{
	uint64_t released[MASK_WORDS];
	const uint64_t cb_released = stage.cb_dirty;

	for (unsigned i = 0; i < MASK_WORDS; i++) {
		released[i] = stage.dirty[i];
		stage.dirty[i] = 0;
	}
	stage.cb_dirty = 0;

	for (unsigned i = 0; i < MASK_WORDS; i++) {
		xxmi::ForEachSetBit(released[i], [&](const unsigned bit) {
			ID3D11ShaderResourceView *view = stage.views[i * 64 + bit];
			if (view)
				view->Release();
		});
	}

	xxmi::ForEachSetBit(cb_released, [&](const unsigned slot) {
		ID3D11Buffer *buffer = stage.cbs[slot].buffer;
		if (buffer)
			buffer->Release();
	});
}

struct SlotDescription {
	std::wstring name;
	bool is_output;
};

static std::optional<SlotDescription> describe_slot(const ResourceCopyTarget &target)
{
	if (target.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
		return std::nullopt;

	const std::wstring stage(1, target.spec.shader_type);
	const std::wstring index = std::to_wstring(target.spec.slot);

	switch (target.spec.type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		return SlotDescription{ stage + L"s-t" + index, false };
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		return SlotDescription{ stage + L"s-cb" + index, false };
	case ResourceCopyTargetType::VERTEX_BUFFER:
		return SlotDescription{ L"vb" + index, false };
	case ResourceCopyTargetType::INDEX_BUFFER:
		return SlotDescription{ L"ib", false };
	case ResourceCopyTargetType::RENDER_TARGET:
		return SlotDescription{ L"o" + index, true };
	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		return SlotDescription{ L"od", true };
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		return SlotDescription{ stage + L"s-u" + index, true };
	case ResourceCopyTargetType::STREAM_OUTPUT:
		return SlotDescription{ L"so" + index, true };
	}

	return std::nullopt;
}

// The element is only known at run time, so the pool template would stand in for every element.
static bool has_dynamic_pool_index(const ResourceCopyTarget &target)
{
	return target.pool_dynamic_index_expression != nullptr;
}

static CustomResource* static_custom_resource_of(ResourceCopyTarget &target)
{
	if (target.spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE
			|| target.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE)
		return nullptr;

	return target.GetCustomResource(nullptr);
}

std::optional<BindConflict> BindHazardTracker::OnCommand(CommandListCommand &command)
{
	// Slot ranges, slot filters and restores bind slots the tracker cannot name;
	// pool copies replace element resources or proxies behind their names.
	if (dynamic_cast<SlotRangeCopyOperation*>(&command)
			|| dynamic_cast<PoolRangeCopyOperation*>(&command)
			|| dynamic_cast<xxmi::PoolCopyOperation*>(&command)
			|| (dynamic_cast<ResourceCopyOperation*>(&command) && typeid(command) != typeid(ResourceCopyOperation))) {
		Reset();
		return std::nullopt;
	}

	ResourceCopyOperation *copy = dynamic_cast<ResourceCopyOperation*>(&command);
	if (!copy)
		return std::nullopt;

	return OnCopy(*copy);
}

std::optional<BindConflict> BindHazardTracker::OnCopy(ResourceCopyOperation &copy)
{
	if (has_dynamic_pool_index(copy.dst) || has_dynamic_pool_index(copy.src)) {
		Reset();
		return std::nullopt;
	}

	if (const CustomResource *assigned = static_custom_resource_of(copy.dst)) {
		OnResourceAssigned(assigned->name);
		return std::nullopt;
	}

	// The slot is only known at run time, or the bind only happens for some sources.
	if (copy.dst.slot_expression || (copy.options & ResourceCopyOptions::UNLESS_NULL)) {
		Reset();
		return std::nullopt;
	}

	const CustomResource *src = static_custom_resource_of(copy.src);
	if (src && (copy.options & ResourceCopyOptions::REFERENCE))
		return OnSlotBind(copy.dst, src->name);

	OnSlotUnbind(copy.dst);
	return std::nullopt;
}

std::optional<BindConflict> BindHazardTracker::OnSlotBind(ResourceCopyTarget &slot, const std::wstring &resource_name)
{
	std::optional<SlotDescription> slot_description = describe_slot(slot);
	if (!slot_description)
		return std::nullopt;

	const std::wstring &name = slot_description->name;
	const bool is_output = slot_description->is_output;
	const SlotClass slot_class = is_output ? SlotClass::OUTPUT : SlotClass::INPUT;
	std::optional<BindConflict> conflict;

	for (const auto &entry : bindings) {
		if (entry.second.resource != resource_name || entry.second.slot_class == slot_class)
			continue;

		conflict = BindConflict{ resource_name, is_output ? entry.first : name, is_output ? name : entry.first };
		break;
	}

	bindings[name] = Binding{ slot_class, resource_name };

	return conflict;
}

void BindHazardTracker::OnSlotUnbind(ResourceCopyTarget &slot)
{
	if (std::optional<SlotDescription> slot_description = describe_slot(slot))
		bindings.erase(slot_description->name);
}

void BindHazardTracker::OnResourceAssigned(const std::wstring &resource_name)
{
	for (auto it = bindings.begin(); it != bindings.end();) {
		if (it->second.resource == resource_name)
			it = bindings.erase(it);
		else
			++it;
	}
}

void BindHazardTracker::Reset()
{
	bindings.clear();
}
