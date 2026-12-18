// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "D3D11CursorState.h"
#include "CommandListLog.h"
#include "../../../Core/CacheReadTypes.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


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
	D3D11_BIND_FLAG bind_flags = (D3D11_BIND_FLAG)0;
	D3D11_RESOURCE_MISC_FLAG misc_flags = (D3D11_RESOURCE_MISC_FLAG)0;

	// Shadows the member for the dynamic slot case (ps-t[$i]):
	unsigned slot = ResolveSlot(state);
	if (slot == UINT_MAX)
		return nullptr;

	switch(spec.type) {
	case ResourceCopyTargetType::CONSTANT_BUFFER:
	{
		// Not written by the call for a stage it does not know, which is a bug:
		// keep the unit conversion below from working on garbage.
		info->offset = 0;
		info->size = 0;

		FlushD3D11ScriptSlots(state);
		GetConstantBuffersBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &buf, &info->offset, &info->size);

		// Derive data offset in bytes from FirstConstant, where each constant is 16 bytes long (4 * 32-bit components).
		// FirstConstant specifies index of the first constant of CB region that is currently visible to shaders (bound via VSSetConstantBuffers1).
		info->offset *= 16;
		// Derive data size in bytes from NumConstants, where each constant is 16 bytes long (4 * 32-bit components).
		// NumConstants define length of CB region in constants that is currently visible to shaders (bound via VSSetConstantBuffers1).
		info->size *= 16;

		return buf;
	}
	case ResourceCopyTargetType::SHADER_RESOURCE:
		FlushD3D11ScriptSlots(state);
		GetShaderResourcesBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &resource_view);
		return resource_from_view(resource_view, info);

	// TODO: case ResourceCopyTargetType::SAMPLER: // Not an ID3D11Resource, need to think about this one
	// TODO: 	break;

	case ResourceCopyTargetType::VERTEX_BUFFER:
		// TODO: If copying this to a constant buffer, provide some
		// means to get the strides + offsets from within the shader.
		// Perhaps as an IniParam, or in another constant buffer?
		state->mContext->mTracker.VertexBuffers(slot, 1, &buf, &info->stride, &info->offset);
		if (buf)
			buf->AddRef();
		return buf;

	case ResourceCopyTargetType::INDEX_BUFFER:
		// TODO: Similar comment as vertex buffers above, provide a
		// means for a shader to get format + offset.
		{
			xxmi::d3d11::IndexBufferBinding index = state->mContext->mTracker.IndexBuffer();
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
				// Optimisation to allow the resource to be set to null without throwing away the cache so we don't endlessly create & destroy temporary resources.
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
				swapchain->GetOrigSwapChain1()->GetBuffer(0, __uuidof(ID3D11Resource), (void**)&res);
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to swap chain\n");
		}
		return res;

	case ResourceCopyTargetType::REAL_SWAP_CHAIN:
		{
			xxmi::d3d11::D3D11SwapChain *swapchain = mDevice->GetSwapChain();
			if (swapchain)
				swapchain->GetOrigSwapChain1()->GetBuffer(0, __uuidof(ID3D11Resource), (void**)&res);
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to real swap chain\n");
		}
		return res;

	case ResourceCopyTargetType::FAKE_SWAP_CHAIN:
		{
			xxmi::d3d11::D3D11SwapChain *swapchain = mDevice->GetSwapChain();
			if (swapchain)
				swapchain->GetBuffer(0, __uuidof(ID3D11Resource), (void**)&res);
			else
				COMMAND_LIST_LOG(state, "  Unable to get access to fake swap chain\n");
		}
		return res;
	}

	return nullptr;
}

// Binds one stream output slot, which means rebinding all four:
// the offset the shader starts writing at goes with the buffer.
static void set_stream_output_slot(D3D11StateTracker &tracker, unsigned slot, ID3D11Buffer *buf, UINT offset)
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
	std::fill_n(so_offsets, D3D11_SO_STREAM_COUNT, UINT(-1));
	so_offsets[slot] = offset;
	tracker.Context()->SOSetTargets(D3D11_SO_STREAM_COUNT, so_bufs, so_offsets);
	tracker.RecordStreamOutputTargets(D3D11_SO_STREAM_COUNT, so_bufs);
	release_slots(so_bufs, D3D11_SO_STREAM_COUNT, slot);
}

// Binds one render target slot.
// D3D11 sets the whole array and the depth target in one call,
// so the rest is read back to be put straight back.
static void set_render_target_slot(D3D11StateTracker &tracker, unsigned slot, ID3D11RenderTargetView *rtv)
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

	tracker.Context()->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view, depth_view);
	tracker.RecordRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view, depth_view);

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

	tracker.Context()->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view, dsv);
	tracker.RecordRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_view, dsv);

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

void ResourceCopyTarget::SetResource(CommandListState *state, const ResourceCopyInfo &binding)
{
	ID3D11DeviceContext1 *mOrigContext1 = state->mOrigContext1;

	// Whatever a resolve made earlier in this run says about a slot, it no longer says it after this.
	// Also on the way in, since ResolveSlot() and the custom resource lookup below evaluate expressions of their own,
	// and one of them could resolve a slot or pool that the copy before this has just replaced:
	InvalidateResolvedAround invalidate(state);

	ID3D11Buffer *buf = nullptr;
	ID3D11ShaderResourceView *resource_view = nullptr;
	ID3D11UnorderedAccessView *unordered_view = nullptr;
	// The vertex buffer and constant buffer region calls take these by address,
	// so they need somewhere of their own to live:
	UINT vb_stride = 0, vb_offset = 0;
	UINT cb_first = 0, cb_count = 0;

	// Shadows the member for the dynamic slot case (ps-t[$i]):
	unsigned slot = ResolveSlot(state);
	if (slot == UINT_MAX)
		return;

	switch(spec.type) {
	case ResourceCopyTargetType::CONSTANT_BUFFER:

		buf = (ID3D11Buffer*)binding.resource;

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
		resource_view = (ID3D11ShaderResourceView*)binding.view;
		if (state->mContext->mPendingBinds.RecordShaderResource(spec.shader_type, slot, resource_view))
			break;
		FlushD3D11ScriptSlots(state);
		SetShaderResourcesBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &resource_view);
		break;

	// TODO: case ResourceCopyTargetType::SAMPLER: // Not an ID3D11Resource, need to think about this one
	// TODO: 	break;

	case ResourceCopyTargetType::VERTEX_BUFFER:
		buf = (ID3D11Buffer*)binding.resource;
		vb_stride = binding.stride;
		vb_offset = binding.offset;
		mOrigContext1->IASetVertexBuffers(slot, 1, &buf, &vb_stride, &vb_offset);
		state->mContext->mTracker.RecordVertexBuffers(slot, 1, &buf, &vb_stride, &vb_offset);
		break;

	case ResourceCopyTargetType::INDEX_BUFFER:
		buf = (ID3D11Buffer*)binding.resource;
		mOrigContext1->IASetIndexBuffer(buf, binding.format, binding.offset);
		state->mContext->mTracker.RecordIndexBuffer(buf, binding.format, binding.offset);
		break;

	// D3D11 unbinds the views of a resource that becomes an output, so the recorded ones have to be bound first:
	case ResourceCopyTargetType::STREAM_OUTPUT:
		FlushD3D11ScriptSlots(state);
		set_stream_output_slot(state->mContext->mTracker, slot, (ID3D11Buffer*)binding.resource, binding.offset);
		break;

	case ResourceCopyTargetType::RENDER_TARGET:
		FlushD3D11ScriptSlots(state);
		set_render_target_slot(state->mContext->mTracker, slot, (ID3D11RenderTargetView*)binding.view);
		break;

	case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		FlushD3D11ScriptSlots(state);
		set_depth_target(state->mContext->mTracker, (ID3D11DepthStencilView*)binding.view);
		break;

	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		FlushD3D11ScriptSlots(state);
		unordered_view = (ID3D11UnorderedAccessView*)binding.view;
		SetUnorderedAccessViewsBatch(state->mContext->mTracker, spec.shader_type, slot, 1, &unordered_view, &binding.uav_counter);
		break;

	case ResourceCopyTargetType::CUSTOM_RESOURCE:
		StoreInCustomResource(state, binding);
		break;

	case ResourceCopyTargetType::THIS_RESOURCE:
		if (state->this_target)
			return state->this_target->SetResource(state, binding);

		if (state->resource) {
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
		// Only way we could "set" a resource to the (fake) back buffer is by copying to it. Might implement overwrites later,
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
			// Look the pool's template up instead of resolving an element (passing no state): every element's flags come from the template,
			// since PropagateFlags updates both and InitializeResource copies the template's metadata.
			// This is called from GetResource() to substantiate the *source* of a copy, before unless_null has had a chance to cancel it,
			// and resolving an element postpones its expiration and can lazily create its resource.
			// A statically indexed element is still returned directly.
			CustomResource* custom_resource = GetCustomResource(nullptr);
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
					return (D3D11_BIND_FLAG)0;
				}
			}
			// Bind flags are unknown since this cannot be resolved until runtime:
			return (D3D11_BIND_FLAG)0;
		case ResourceCopyTargetType::INI_PARAMS:
		case ResourceCopyTargetType::SWAP_CHAIN:
		case ResourceCopyTargetType::CPU:
			// N/A since swap chain can't be set as a destination
			return (D3D11_BIND_FLAG)0;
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
