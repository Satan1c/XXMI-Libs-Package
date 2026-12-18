// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/CacheReadTypes.h"
#include "../../../Core/FilterIndexLookup.h"
#include "../../../Core/Hash.h"
#include "D3D11Operands.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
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


namespace ResourcePropertyResult {
	constexpr float UNKNOWN             = -1.0f;
	constexpr float RESOURCE_NOT_FOUND  = -2.0f;
	constexpr float NOT_A_BUFFER        = -3.0f;
	constexpr float NOT_A_TEXTURE       = -4.0f;
}

static ResourceDescInfo describe_resource(ID3D11Resource *resource)
{
	ResourceDescInfo info;

	resource->GetType(&info.dimension);

	switch (info.dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
		{
			D3D11_BUFFER_DESC desc;
			static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);
			info.width = desc.ByteWidth;
			info.stride = desc.StructureByteStride;
			info.bind_flags = desc.BindFlags;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
		{
			D3D11_TEXTURE1D_DESC desc;
			static_cast<ID3D11Texture1D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = 1;
			info.array_size = desc.ArraySize;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
		{
			D3D11_TEXTURE2D_DESC desc;
			static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = desc.Height;
			info.array_size = desc.ArraySize;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
		{
			D3D11_TEXTURE3D_DESC desc;
			static_cast<ID3D11Texture3D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = desc.Height;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
	}

	return info;
}

// Read on the first ask, and handed to every later property of the same resolve.
const ResourceDescInfo &ResolvedResource::Description()
{
	if (!described) {
		desc = describe_resource(info.resource);
		described = true;
	}

	return desc;
}

bool ResolvedResource::FilterIndex(float *filter_index) const
{
	if (!filtered)
		return false;

	*filter_index = filter;
	return true;
}

void ResolvedResource::SetFilterIndex(float filter_index)
{
	filter = filter_index;
	filtered = true;
}

void ResolvedResource::Release()
{
	if (info.resource)
		info.resource->Release();
	if (info.view)
		info.view->Release();

	key = ResolvedResourceKey();
	info = ResourceCopyInfo();
	described = false;
	filtered = false;
}

// A run has a state of its own, so there is never a scope already open on it to share.
// The references the resolves took are dropped when the run ends.
ResolvedResourceScope::ResolvedResourceScope(CommandListState *state) :
	owner(state)
{
	owner->resolved_resources = reinterpret_cast<ResolvedResource*>(storage);
	owner->resolved_capacity = CAPACITY;
	owner->resolved_count = 0;
}

ResolvedResourceScope::~ResolvedResourceScope()
{
	for (unsigned i = 0; i < owner->resolved_count; i++)
		owner->resolved_resources[i].Release();

	owner->resolved_resources = nullptr;
	owner->resolved_capacity = 0;
	owner->resolved_count = 0;
}

// Whether resolving the target, or reading a property off it, can flush the pending binds:
// a t or cb slot is read from the pipeline, and an argument such as the offset of HashRegion is an expression that may read one.
static bool resolve_may_flush(const ResourceCopyTarget &target)
{
	switch (target.spec.type) {
		case ResourceCopyTargetType::SHADER_RESOURCE:
		case ResourceCopyTargetType::CONSTANT_BUFFER:
		case ResourceCopyTargetType::THIS_RESOURCE:
			return true;
	}

	return target.member_args[0].type != MemberArg::Type::None;
}

// Resolves the target for a property read or a filter index comparison.
// A resolve of the same resource made earlier in this run is handed back instead,
// and a new one is kept for the rest of the run.
// `local` is where a resolve goes when there is no cache to keep it in, and is the caller's to release.
ResolvedResource *ResourceCopyTarget::ResolveForProperty(CommandListState *state, ResolvedResource *local, CustomResource *custom_resource)
{
	ResolvedResource *entry = local;
	bool custom = spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE;

	// Before the entry below is taken, never inside GetResource() or while it is in use:
	// a flush empties the cache, which would release the entry under whoever holds it.
	// The pipeline cannot be bound to again until this read is over, since expressions do not bind:
	if (state && resolve_may_flush(*this))
		FlushD3D11ScriptSlots(state);

	// Resolved here rather than inside GetResource(),
	// so that a dynamic pool index is evaluated once and its element can go in the key:
	if (custom && !custom_resource)
		custom_resource = GetCustomResource(state);

	// An unassigned pool element has nothing to resolve:
	// handing it to GetResource() would evaluate its index a second time.
	if (custom && !custom_resource)
		return local;

	// A slot given as an expression is left out:
	// resolving it is GetResource()'s job,
	// and asking for it here as well would evaluate that expression, and repeat anything it warns about, a second time.
	// The back buffer is left out because holding a reference on it blocks ResizeBuffers(),
	// which is what forbid_view_cache already says about it.
	if (state && state->resolved_resources && !slot_expression && !spec.forbid_view_cache) {
		ResolvedResourceKey key;
		key.type = spec.type;
		key.shader_type = spec.shader_type;
		key.slot = spec.slot;
		key.custom_resource = custom_resource;
		key.pool = custom_resource_pool;

		for (unsigned i = 0; i < state->resolved_count; i++) {
			if (state->resolved_resources[i].key == key)
				return &state->resolved_resources[i];
		}

		if (state->resolved_count < state->resolved_capacity) {
			entry = new (&state->resolved_resources[state->resolved_count++]) ResolvedResource();
			entry->key = key;
		}
	}

	entry->info.resource = GetResource(state, &entry->info, nullptr, custom_resource);
	return entry;
}

ResolvedResourceRead::ResolvedResourceRead(ResourceCopyTarget &target, CommandListState *state, CustomResource *custom_resource) :
	resolved(target.ResolveForProperty(state, &local, custom_resource))
{
}

ResolvedResourceRead::~ResolvedResourceRead()
{
	if (resolved == &local)
		local.Release();
}

// A custom resource answers for a property out of its own metadata,
// which lets an ini line read back what it asked for before the resource exists.
// Returns true with no metadata for ordinary targets.
// Returns false for a pool element that is not assigned yet:
// it has no metadata to answer from,
// and must not reach GetResource(), whose CUSTOM_RESOURCE case dereferences it without a null check.
bool ResourceCopyTarget::TryResolvePropertyMetadata(CommandListState *state, CustomResource **custom_resource)
{
	*custom_resource = nullptr;

	if (spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE)
		return true;

	*custom_resource = GetCustomResource(state);
	return *custom_resource != nullptr;
}

// The bookkeeping every <target>->Property accessor shares:
// resolve the target, read one property off the resource,
// then release what the resolve took unless it is being kept for the rest of the run.
// A target with nothing bound reads as RESOURCE_NOT_FOUND,
// and read() returns UNKNOWN for a resource that cannot answer for the property.
template <typename ReadProperty>
float ResourceCopyTarget::ResourceProperty(CommandListState *state, ReadProperty read, CustomResource *custom_resource)
{
	ResolvedResourceRead resolved(*this, state, custom_resource);

	float ret = ResourcePropertyResult::RESOURCE_NOT_FOUND;
	if (resolved->info.resource)
		ret = read(*resolved);

	return ret;
}

// Where in the buffer the slot's contents start.
// A vertex or index buffer is offset by the draw call as well as by the bind,
// which is what the call_info is for;
// a constant buffer carries only the offset it was bound at.
UINT ResourceCopyTarget::BufferRegionOffset(CommandListState *state, const ResourceCopyInfo &info)
{
	switch (spec.type) {
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return GetVertexBufferRegionOffset(info.stride, state->call_info, info.offset);
		case ResourceCopyTargetType::INDEX_BUFFER:
			return GetIndexBufferRegionOffset(info.format, state->call_info, info.offset);
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return info.offset;
	}

	return 0;
}

// Every <target>->Property below reads from the resource description rather than from the view,
// so for a texture array or a mip level SRV they report the whole resource,
// not the part the view exposes.

float ResourceCopyTarget::GetResourceStride(CommandListState* state)
{
	// Constant Buffers have fixed stride of 16 bytes (4 x 32-bit values).
	if (spec.type == ResourceCopyTargetType::CONSTANT_BUFFER)
		return 16.0f;

	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource) {
		if (custom_resource->ini_desc.override_stride != -1)
			return (float)custom_resource->ini_desc.override_stride;

		if (custom_resource->OverrideFormat() != (DXGI_FORMAT)-1 &&
			custom_resource->OverrideFormat() != DXGI_FORMAT_UNKNOWN)
			return (float)dxgi_format_size(custom_resource->OverrideFormat());
	}

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		if (resolved.info.stride)
			return (float)resolved.info.stride;

		const ResourceDescInfo &desc = resolved.Description();
		if (!desc.is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		// A buffer that is not structured has no stride of its own to report:
		return desc.stride ? (float)desc.stride : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceFormat(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource) {
		if (custom_resource->OverrideFormat() != (DXGI_FORMAT)-1 &&
			custom_resource->OverrideFormat() != DXGI_FORMAT_UNKNOWN)
			return (float)custom_resource->OverrideFormat();

		if (custom_resource->format != DXGI_FORMAT_UNKNOWN)
			return (float)custom_resource->format;
	}

	// The slot's own format first, then the view's, then the resource's:
	return ResourceProperty(state, [this](ResolvedResource &resolved) {
		DXGI_FORMAT format = resolved.info.format;

		if (format == DXGI_FORMAT_UNKNOWN && resolved.info.view)
			format = GetViewInfo(spec.type, resolved.info.view).format;

		if (format == DXGI_FORMAT_UNKNOWN)
			format = resolved.Description().format;

		return format == DXGI_FORMAT_UNKNOWN ? ResourcePropertyResult::UNKNOWN : (float)format;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceWidth(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_width != -1)
		return (float)custom_resource->ini_desc.override_width;

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture() ? (float)desc.width : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceHeight(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_height != -1)
		return (float)custom_resource->ini_desc.override_height;

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture() ? (float)desc.height : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceArray(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_array != -1)
		return (float)custom_resource->ini_desc.override_array;

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		// A 3D texture has depth where the others have an array,
		// and reads as NOT_A_TEXTURE here rather than reporting one:
		const ResourceDescInfo &desc = resolved.Description();
		return desc.has_array()
			? (float)desc.array_size : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceMips(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_mips != -1)
		return (float)custom_resource->ini_desc.override_mips;

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture()
			? (float)desc.mip_levels : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceHammingDistance(CommandListState* state)
{
	float ret = ResourcePropertyResult::UNKNOWN;

	uint64_t resource_dhash = 0;
	bool has_resource_dhash = false;

	// GetDhash() binds cs-t0.
	// Flushed before the resolve, as a flush drops cached resolves:
	FlushD3D11ScriptSlots(state);

	ResourceCopyInfo info;
	ID3D11Resource* resource = GetResource(state, &info);
	ID3D11View* view = info.view;

	if (!resource)
	{
		ret = ResourcePropertyResult::RESOURCE_NOT_FOUND;
		goto cleanup;
	}

	has_resource_dhash = GetDhash(state->mContext, resource, G->resources.dhash_mip_size, G->resources.dhash_allow_rehash, resource_dhash, view);

	if (has_resource_dhash)
	{
		auto* target_ptr = member_args[0].filter.get();

		if (target_ptr)
		{
			ResourceFilter* resource_filter = target_ptr->GetFilter();

			if (resource_filter)
			{
				const uint64_t reference_dhash = resource_filter->match_dhash;
				ret = static_cast<float>(xxmi::core::HammingDistance(reference_dhash, resource_dhash));
			}
		}
	}

cleanup:

	if (resource)
		resource->Release();

	if (view)
		view->Release();

	return ret;
}

// Returns the D3D11_BIND_FLAGs of a resource.
D3D11_BIND_FLAG ResourceCopyTarget::GetResourceBindFlags(CommandListState *state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return (D3D11_BIND_FLAG)0;

	if (custom_resource)
		return custom_resource->bind_flags;

	// Not through ResourceProperty(): bind flags are not a float,
	// and a target with nothing bound simply has none, which 0 already says.
	ResolvedResourceRead resolved(*this, state, custom_resource);

	D3D11_BIND_FLAG ret = (D3D11_BIND_FLAG)0;
	if (resolved->info.resource)
		ret = (D3D11_BIND_FLAG)resolved->Description().bind_flags;

	return ret;
}

float ResourceCopyTarget::GetResourceSize(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->buf_size > 0)
		return (float)custom_resource->buf_size;

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		if (resolved.info.size)
			return (float)resolved.info.size;

		const ResourceDescInfo &desc = resolved.Description();
		if (!desc.is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		return desc.width ? (float)desc.width : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceOffset(CommandListState* state)
{
	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		switch (spec.type) {
			case ResourceCopyTargetType::VERTEX_BUFFER:
			case ResourceCopyTargetType::INDEX_BUFFER:
			case ResourceCopyTargetType::CONSTANT_BUFFER:
				return (float)BufferRegionOffset(state, resolved.info);
		}

		// Every other buffer slot is bound whole:
		return ResourcePropertyResult::UNKNOWN;
	});
}

float ResourceCopyTarget::GetResourceRegionHash(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		UINT region_offset = BufferRegionOffset(state, resolved.info) + (UINT)member_args[0].GetValue(state);
		UINT region_size = (UINT)member_args[1].GetValue(state);

		uint32_t region_hash = GetRegionHash(state->mContext, static_cast<ID3D11Buffer*>(resolved.info.resource),
				region_offset, region_size, custom_resource);

		//LogOverlay(LOG_INFO, "^- hash=%08lx offset=%d (arg0=%d) size=%d (arg1=%d)\n", region_hash, region_offset, (UINT)member_args[0].GetValue(), region_size, (UINT)member_args[1].GetValue());

		return region_hash ? xxmi::core::EncodeFloat30(xxmi::core::HashUnsigned32(region_hash)) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceSpatialHash(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		UINT region_offset = BufferRegionOffset(state, resolved.info);
		// The cell coordinates below are in floats, not bytes,
		// so a constant buffer's byte offset has to come down to the same unit:
		if (spec.type == ResourceCopyTargetType::CONSTANT_BUFFER)
			region_offset /= 4;

		UINT offset_x = region_offset + (UINT)member_args[0].GetValue(state);
		UINT offset_y = region_offset + (UINT)member_args[1].GetValue(state);
		UINT offset_z = region_offset + (UINT)member_args[2].GetValue(state);
		float cell_size = member_args[3].GetValue(state);

		uint32_t spatial_hash = GetSpatialHash(state->mContext, static_cast<ID3D11Buffer*>(resolved.info.resource),
				offset_x, offset_y, offset_z, cell_size, custom_resource);

		//LogOverlay(LOG_INFO, "GetResourceSpatialHash hash=%08lx x=%.3f y=%.3f z=%.3f\n", spatial_hash, member_args[0].GetValue(), member_args[1].GetValue(), member_args[2].GetValue());

		return spatial_hash ? xxmi::core::BitCastToFloat(spatial_hash) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetPoolElementLastFrame(CommandListState* state)
{
	if (!custom_resource_pool)
		return 0.0f;

	float id = member_args[0].GetValue(state);

	CustomResourcePool* pool = custom_resource_pool->ResolvePool();

	return (float)pool->GetLastUpdateFrame(id, false);
}
