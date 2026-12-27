// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Core/Values.h"
#include "Core/Expressions/Expressions.h"
#include "Core/ResourceRegions.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Platform/Windows/Os/System.h"

// Whether a source names a single pool element (PoolFoo[0], PoolFoo[$i]),
// which the caller resolves once so that GetResource does not evaluate the index again.
static bool names_pool_element(const ResourceCopyTarget &target)
{
	return target.custom_resource_pool && !target.IsRange() && target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE;
}

// An element is assigned as if it had been named directly,
// through a local target rather than `dst` rewritten for the duration:
// `dst` belongs to the command and is shared by every context running it.
// A bare target is enough:
// a custom resource destination is only asked for its type and its element,
// and caches the resource and view on the element itself,
// so none of the expressions `dst` owns (and cannot copy) apply.
static ResourceCopyTarget target_of_element(CustomResource *element)
{
	ResourceCopyTarget target;
	target.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	target.SetCustomResource(element);

	return target;
}

static void SetViewportFromResource(const CommandListState *state, ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	ID3D11Texture1D *tex1d;
	ID3D11Texture2D *tex2d;
	ID3D11Texture3D *tex3d;
	D3D11_TEXTURE1D_DESC tex1d_desc;
	D3D11_TEXTURE2D_DESC tex2d_desc;
	D3D11_TEXTURE3D_DESC tex3d_desc;
	D3D11_VIEWPORT viewport = {0, 0, 0, 0, D3D11_MIN_DEPTH, D3D11_MAX_DEPTH};

	// TODO: Could handle mip-maps from a view like the CD3D11_VIEWPORT
	// constructor, but we aren't using them elsewhere so don't care yet.
	resource->GetType(&dimension);
	switch(dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			// TODO: Width = NumElements
			return;
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			tex1d = static_cast<ID3D11Texture1D*>(resource);
			tex1d->GetDesc(&tex1d_desc);
			viewport.Width = static_cast<float>(tex1d_desc.Width);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			tex2d = static_cast<ID3D11Texture2D*>(resource);
			tex2d->GetDesc(&tex2d_desc);
			viewport.Width = static_cast<float>(tex2d_desc.Width);
			viewport.Height = static_cast<float>(tex2d_desc.Height);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			tex3d = static_cast<ID3D11Texture3D*>(resource);
			tex3d->GetDesc(&tex3d_desc);
			viewport.Width = static_cast<float>(tex3d_desc.Width);
			viewport.Height = static_cast<float>(tex3d_desc.Height);
	}

	state->mOrigContext1->RSSetViewports(1, &viewport);
	state->mContext->mTracker.RecordViewports(1, &viewport);
}

static void ResolveMSAA(ID3D11Resource *dst_resource, ID3D11Resource *src_resource, const CommandListState *state)
{
	UINT item, level, index, support;
	D3D11_RESOURCE_DIMENSION dst_dimension;
	ID3D11Texture2D *src, *dst;
	D3D11_TEXTURE2D_DESC desc;
	DXGI_FORMAT fmt;
	HRESULT hr;

	dst_resource->GetType(&dst_dimension);
	if (dst_dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		return;

	src = static_cast<ID3D11Texture2D*>(src_resource);
	dst = static_cast<ID3D11Texture2D*>(dst_resource);

	dst->GetDesc(&desc);
	fmt = EnsureNotTypeless(desc.Format);

	hr = state->mOrigDevice1->CheckFormatSupport( fmt, &support );
	if (FAILED(hr) || !(support & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE)) {
		// TODO: Implement a fallback using a SM5 shader to resolve it
		LogInfo("Resource copy cannot resolve MSAA format %d\n", fmt);
		return;
	}

	for (item = 0; item < desc.ArraySize; item++) {
		for (level = 0; level < desc.MipLevels; level++) {
			index = D3D11CalcSubresource(level, item, std::max(desc.MipLevels, 1u));
			state->mOrigContext1->ResolveSubresource(dst, index, src, index, fmt);
		}
	}
}

// All zero for a texture, which has no bytes that a region could select.
static D3D11_BUFFER_DESC GetBufferDesc(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	D3D11_BUFFER_DESC desc = {};

	resource->GetType(&dimension);
	if (dimension == D3D11_RESOURCE_DIMENSION_BUFFER)
		static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);

	return desc;
}

static UINT GetStructureStride(const D3D11_BUFFER_DESC &desc)
{
	return desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED ? desc.StructureByteStride : 0;
}

// False when the region has no data in the source, so nothing was copied.
static bool SpecialCopyBufferRegion(ID3D11Resource *dst_resource,ID3D11Resource *src_resource,
		const CommandListState *state, UINT *src_offset, UINT size)
{
	// Copy a byte range from the source buffer into the destination, starting at destination offset 0.
	// This also handles buffer conversions that require a region copy,
	// including constant-buffer size and alignment constraints.
	D3D11_BOX src_box;

	const D3D11_BUFFER_DESC src_desc = GetBufferDesc(src_resource);
	const D3D11_BUFFER_DESC dst_desc = GetBufferDesc(dst_resource);
	const UINT dst_stride = GetStructureStride(dst_desc);
	const UINT stride = dst_stride ? dst_stride : GetStructureStride(src_desc);

	xxmi::CacheCopyRange range;
	const bool has_data = xxmi::clamp_region_copy(src_desc.ByteWidth, dst_desc.ByteWidth, stride, *src_offset, size, &range);

	// We have effectively removed the offset during the region copy,
	// so set it to 0 to make sure nothing will try to use it again elsewhere:
	*src_offset = 0;

	if (!has_data)
		return false;

	src_box.left = static_cast<UINT>(range.offset);
	src_box.right = static_cast<UINT>(range.offset + range.size);
	src_box.top = 0;
	src_box.bottom = 1;
	src_box.front = 0;
	src_box.back = 1;

	state->mOrigContext1->CopySubresourceRegion(dst_resource, 0, 0, 0, 0, src_resource, 0, &src_box);

	return true;
}

ResourceCopyOperation::ResourceCopyOperation() :
	options(ResourceCopyOptions::INVALID),
	cached_resource(nullptr),
	cached_view(nullptr)
{
}

ResourceCopyOperation::~ResourceCopyOperation()
{
	if (cached_resource)
		cached_resource->Release();

	if (cached_view)
		cached_view->Release();
}

bool ViewMatchesResource(ID3D11View *view, const ID3D11Resource *resource)
{
	ID3D11Resource *tmp_resource = nullptr;

	view->GetResource(&tmp_resource);
	if (!tmp_resource)
		return false;
	tmp_resource->Release();

	return (tmp_resource == resource);
}

// Returns the equivelent target type of built in targets with pre-existing views,
// so that we don't go and create a view cache when we already have one we could use directly:
static ResourceCopyTargetType EquivTarget(ResourceCopyTargetType type)
{
	switch(type) {
		case ResourceCopyTargetType::INI_PARAMS:
		case ResourceCopyTargetType::CURSOR_MASK:
		case ResourceCopyTargetType::CURSOR_COLOR:
			return ResourceCopyTargetType::SHADER_RESOURCE;
	}
	return type;
}

// The source's own view, if it is a view of dst_resource of the kind the destination takes.
// A custom resource holds a view of any kind;
// a pipeline slot needs one of its own kind, which only a QueryInterface can confirm,
// since the target type a view came from says nothing about what it is.
//
// Widening the target type comparison this replaces to also accept a custom resource on either side would be shorter,
// but SetResource casts a view straight to the destination's type:
// a shader resource view stored on a resource later bound as cs-u0 would reach CSSetUnorderedAccessViews.
//
// SlotRangeCopyOperation::ViewForSlot applies the same rule to ranges and is not reused here:
// it is a member of the range operation,
// covers only shader resource and unordered access views, and returns a reference its caller owns,
// where this borrows the source's.
static ID3D11View* UsableRefView(const ResourceCopyTarget *dst, const CommandListState *state,
		ID3D11View *view, const ID3D11Resource *resource)
{
	ResourceCopyTargetType type = dst->spec.type;
	const IID *iid;
	void *typed = nullptr;

	if (!view || !ViewMatchesResource(view, resource))
		return nullptr;

	if (type == ResourceCopyTargetType::THIS_RESOURCE) {
		if (!state->this_target)
			return nullptr;
		type = state->this_target->spec.type;
	}

	switch (EquivTarget(type)) {
		case ResourceCopyTargetType::CUSTOM_RESOURCE:
			return view;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			iid = &__uuidof(ID3D11ShaderResourceView);
			break;
		case ResourceCopyTargetType::RENDER_TARGET:
			iid = &__uuidof(ID3D11RenderTargetView);
			break;
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
			iid = &__uuidof(ID3D11DepthStencilView);
			break;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			iid = &__uuidof(ID3D11UnorderedAccessView);
			break;
		default:
			return nullptr;
	}

	if (FAILED(view->QueryInterface(*iid, &typed)))
		return nullptr;
	// The destination borrows the source's reference, as it did when this was a target type comparison.
	// SetResource() AddRef()s what it stores:
	(static_cast<IUnknown*>(typed))->Release();
	return view;
}

// The copy pipeline, from one "dst = <copy|ref> src" ini line:
//
//   run()                      resolves the source, dispatches on destination
//    CopyResourceToPool()      a pool destination: once per element
//     CopyResourceToTarget()   all of the below, for one destination
//      PrepareDestination()    where to cache the result, whether to go ahead
//      CopyToCachedResource()  copy: into a resource of our own
//      ReferenceSource()       ref: the source resource itself
//      BindCopyResult()        creates the view the slot needs, then binds
//       SetOrDeferResource()   binds now, or hands the binding to a slot range
//
// Two references are in play throughout.
// The source's is held by whoever resolved it;
// the cache's by this operation, or by the custom resource being copied to.
// Nothing in between takes one of its own:
// SetResource() and the pending binds AddRef() what they are handed.
void ResourceCopyOperation::CopyResourceToResource(CommandListState* state, const ResourceCopyInfo& src_info)
{
	// Resolving an element that the copy leaves alone would postpone its expiration.
	const bool keeps_destination = !src_info.resource && (options & ResourceCopyOptions::UNLESS_NULL);

	if (keeps_destination || !names_pool_element(dst)) {
		CopyResourceToTarget(state, dst, src_info);
		return;
	}

	// The stages below ask for the destination more than once, and each time would evaluate its index again.
	ResourceCopyTarget element_target = target_of_element(dst.GetCustomResource(state, true));
	CopyResourceToTarget(state, element_target, src_info);
}

void ResourceCopyOperation::CopyResourceToTarget(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo src_info)
{
	if (!src_info.resource) {
		COMMAND_LIST_LOG(state, "  Copy source was NULL\n");
		if (!(options & ResourceCopyOptions::UNLESS_NULL)) {
			// Still set destination to nullptr:
			// if we are copying a resource we generally expect it to be there,
			// and this will make errors more obvious if we copy something that doesn't exist.
			// This behaviour can be overridden with the unless_null keyword.
			SetOrDeferResource(state, dst_target, ResourceCopyInfo());
		}
		return;
	}

	ResourceCopyCache cache;
	if (!PrepareDestination(state, dst_target, &src_info, &cache))
		return;

	const bool is_reference = !(options & ResourceCopyOptions::COPY_MASK);
	const xxmi::ConstantBufferWindow bound_window = is_reference ? constant_buffer_window(src_info) : xxmi::ConstantBufferWindow();

	FillInMissingInfo(src.spec.type, src_info.resource, &src_info);

	if (G->analysis.analyse_frame)
		LogBindFlags(state, dst_target, cache, src_info);

	// What the destination slot ends up bound to.
	// The resource, the view and the size are its own;
	// the rest is taken from the source, once the stage below has refined it:
	ResourceCopyInfo dst_info;
	dst_info.size = bound_window.size;
	bool have_destination = true;

	// Region(offset, size) is a byte offset and a byte count.
	// The size is the requested destination copy size,
	// and the copy helper works out the exclusive source end from both:
	if (src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION) {
		src_info.offset = xxmi::uint_from_float(src.member_args[0].GetValue(state));
		dst_info.size = xxmi::uint_from_float(src.member_args[1].GetValue(state));
	}

	if (!is_reference)
		have_destination = CopyToCachedResource(state, dst_target, &src_info, cache, &dst_info);
	else
		ReferenceSource(state, dst_target, &src_info, cache, &dst_info);

	if (have_destination) {
		dst_info.TakeLayoutFrom(src_info);
		dst_info.uav_counter = src_info.uav_counter;
		BindCopyResult(state, dst_target, src_info, cache, &dst_info);
	}

	// A cached view holds a reference on its resource until the next run.
	// The back buffer cannot allow that - it would block ResizeBuffers().
	// The no_view_cache option asks for the same by hand:
	if ((options & ResourceCopyOptions::NO_VIEW_CACHE || src.spec.forbid_view_cache) && *cache.view)
	{
		(*cache.view)->Release();
		*cache.view = nullptr;
	}
}

// Settles where this copy caches what it creates,
// and everything else about the destination that has to be known up front.
// False means the copy must not go ahead at all.
bool ResourceCopyOperation::PrepareDestination(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, ResourceCopyCache* cache)
{
	if (dst_target.spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE) {
		cache->resource = &cached_resource;
		cache->pool = &resource_pool;
		cache->view = &cached_view;
		return true;
	}

	// If we're copying to a custom resource,
	// use the resource & view in the CustomResource directly as the cache,
	// instead of the cache in the ResourceCopyOperation.
	// This will reduce the number of extra resources we have floating around,
	// if copying something to a single custom resource from multiple shaders.
	CustomResource* custom_resource = dst_target.GetCustomResource(state, true);

	cache->custom_resource = custom_resource;
	cache->resource = &custom_resource->resource;
	cache->device = &custom_resource->device;
	cache->pool = &custom_resource->resource_pool;
	cache->view = &custom_resource->view;

	const UINT source_stride = stride_of_source(src.spec.type, *src_info);

	if (!PrepareCustomDestination(state, custom_resource, src_info))
		return false;

	// Recorded for ->SourceStride:
	// the stride the data was written with, rather than the destination's own.
	// A custom resource source passes on the stride it recorded in turn,
	// so that a chain of copies still reports the stride it started out with:
	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE) {
		const CustomResource* src_custom_resource = src_info->custom_source;
		custom_resource->source_stride = src_custom_resource->source_stride > 0 ? src_custom_resource->source_stride : source_stride;
	} else {
		custom_resource->source_stride = source_stride;
	}

	return true;
}

bool ResourceCopyOperation::PrepareCustomDestination(CommandListState* state, CustomResource* custom_resource, ResourceCopyInfo* src_info)
{
	if (!WithinCopyBudget(state, custom_resource))
		return false;

	custom_resource->OverrideOutOfBandInfo(&src_info->format, &src_info->stride);
	return true;
}

// max_copies_per_frame throttles a copy that is too expensive to repeat.
// The count lives on the destination, so all of its copies share one budget.
bool ResourceCopyOperation::WithinCopyBudget(CommandListState* state, CustomResource* custom_resource)
{
	if (!custom_resource->ini_desc.max_copies_per_frame)
		return true;

	if (custom_resource->frame_no != G->timing.frame_no) {
		custom_resource->frame_no = G->timing.frame_no;
		custom_resource->copies_this_frame = 1;
		return true;
	}

	if (custom_resource->copies_this_frame++ < custom_resource->ini_desc.max_copies_per_frame)
		return true;

	COMMAND_LIST_LOG(state, "  max_copies_per_frame exceeded\n");
	Profiling::max_copies_per_frame_exceeded++;
	return false;
}

// Frame analysis only:
// view creation below usually fails on a missing bind flag,
// so log both ends of the copy before trying it.
void ResourceCopyOperation::LogBindFlags(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyCache& cache, const ResourceCopyInfo& src_info) const
{
	const UINT src_bind_flags = get_resource_bind_flags(src_info.resource);
	// Reuse the already resolved custom resource,
	// to avoid evaluating a dynamic pool index twice:
	const D3D11_BIND_FLAG dst_bind_flags = cache.custom_resource ? cache.custom_resource->bind_flags : dst_target.BindFlags(state);

	COMMAND_LIST_LOG(state, "  src bind_flags=0x%03x [%S] dst bind_flags=0x%03x [%S]\n",
		src_bind_flags, lookup_enum_bit_names(CustomResourceBindFlagNames, static_cast<CustomResourceBindFlags>(src_bind_flags)).c_str(),
		dst_bind_flags, lookup_enum_bit_names(CustomResourceBindFlagNames, static_cast<CustomResourceBindFlags>(dst_bind_flags)).c_str());

	if (!(options & ResourceCopyOptions::COPY_MASK) && (dst_bind_flags & ~src_bind_flags))
		COMMAND_LIST_LOG(state, "  WARNING: referenced resource is missing bind flags required by destination, view creation will fail\n");
}

// Copies the source into a resource of the destination's own,
// created or resized to suit it first.
// False if there is no such resource to bind.
bool ResourceCopyOperation::CopyToCachedResource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info)
{
	// A failed recreate leaves the custom resource changed with no SetResource to invalidate after it:
	invalidate_resolved_resources(state);

	RecreateCompatibleResource(log_line ? log_line : &ini_line, &src, &dst_target, src_info->resource, cache.resource, cache.pool, src_info->view, cache.view,
		state, options, src_info->stride, src_info->offset, src_info->format, &src_info->size, &dst_info->size);

	if (!*cache.resource) {
		COMMAND_LIST_LOG(state, "  error creating/updating destination resource\n");
		return false;
	}

	dst_info->resource = *cache.resource;
	dst_info->view = *cache.view;
	// A custom resource remembers which device created the resource it holds,
	// so that expire() can tell a device swap from a false alarm:
	if (cache.device)
		*cache.device = state->mOrigDevice1;

	// A buffer here can sit at the address of a released game buffer whose hashes are still cached,
	// and the copies below write through the unhooked context, so nothing else drops them:
	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource) {
		CriticalSectionGuard(&G->locks.mCriticalSection);
		InvalidateRegionHashesForDataChange(dst_info->resource, 0, UINT_MAX);
	}

	if (options & ResourceCopyOptions::COPY_DESC) {
		// RecreateCompatibleResource has already done the work
		COMMAND_LIST_LOG(state, "  copying resource description\n");
	} else if (options & ResourceCopyOptions::RESOLVE_MSAA) {
		COMMAND_LIST_LOG(state, "  resolving MSAA\n");
		Profiling::msaa_resolutions++;
		ResolveMSAA(dst_info->resource, src_info->resource, state);
	} else if (dst_info->size) {
		// A destination size of its own means only part of the source fits,
		// so the copy is of that region alone:
		COMMAND_LIST_LOG(state, "  performing region copy (src_stride=%d src_offset=%d src_size=%d dst_size=%d)\n",
			src_info->stride, src_info->offset, src_info->size, dst_info->size);
		Profiling::buffer_region_copies++;

		// A reference to a region keeps the size of that region, and an explicit region replaces it:
		UINT copy_size = dst_info->size;
		if (src.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE_REGION)
			copy_size = std::min(copy_size, src_info->size);

		if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource)
			cache.custom_resource->SetHandleInfo(src_info->resource, src_info->offset, copy_size, 0);
		// Clears src_info's offset:
		// the region lands at the start of the destination,
		// so nothing downstream may apply it a second time.
		if (!SpecialCopyBufferRegion(dst_info->resource, src_info->resource, state, &src_info->offset, copy_size))
			WarnNothingToCopy(state);
	} else {
		COMMAND_LIST_LOG(state, "  performing full copy (src_stride=%d src_offset=%d src_size=%d)\n",
			src_info->stride, src_info->offset, src_info->size);
		Profiling::resource_full_copies++;
		if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource)
			cache.custom_resource->SetHandleInfo(src_info->resource, 0, dst_info->size, 0);
		state->mOrigContext1->CopyResource(dst_info->resource, src_info->resource);
	}

	return true;
}

// Points the hash data of a custom resource at the part of the source it refers to.
void ResourceCopyOperation::SetRefHandleInfo(CustomResource* custom_resource, const ResourceCopyInfo& src_info, UINT size)
{
	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID)
		custom_resource->SetHandleInfo(src_info.resource, src_info.offset, size, src_info.offset);
}

// A "ref" copy binds the source resource itself.
// Nothing is copied and no resource is created.
// At most it needs a view of the kind the destination's slot takes,
// which BindCopyResult() creates when the source has none to reuse.
void ResourceCopyOperation::ReferenceSource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info)
{
	COMMAND_LIST_LOG(state, "  copying by reference (src_stride=%d src_offset=%d src_size=%d dst_size=%d)\n",
		src_info->stride, src_info->offset, src_info->size, dst_info->size);
	Profiling::resource_reference_copies++;

	if (cache.custom_resource)
		SetRefHandleInfo(cache.custom_resource, *src_info, dst_info->size ? dst_info->size : src_info->size);

	dst_info->resource = src_info->resource;
	dst_info->view = UsableRefView(&dst_target, state, src_info->view, dst_info->resource);

	// Failing that, a view this operation cached earlier will do,
	// but only if it is still a view of this resource:
	// the reference it was created for may have moved on.
	if (!dst_info->view && *cache.view) {
		if (ViewMatchesResource(*cache.view, dst_info->resource)) {
			dst_info->view = *cache.view;
		} else {
			LogDebug("Resource copying: Releasing stale view cache\n");
			(*cache.view)->Release();
			*cache.view = nullptr;
		}
	}
}

// Binds whatever the copy or the reference produced to the destination slot.
void ResourceCopyOperation::BindCopyResult(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info)
{
	if (!dst_info->view) {
		// Described by the source either way:
		// a copy's destination resource was created to match it,
		// and a reference is the source resource.
		dst_info->view = CreateCompatibleView(&dst_target, dst_info->resource, state, src_info, options);
		// Not checking for nullptr return,
		// as view's are not applicable to all types. Legitimate failures are logged.
		*cache.view = dst_info->view;
	}

	// SetResource supports branching to SetConstantBuffers1 when offset and size are specified.
	// 
	// For `ref` copy to DST ConstantBuffer with `->Region` specified for SRC, we should use SetConstantBuffers1.
	//   `cs-cb0 = ref vs-cb0->Region($offset, $size)`
	// 
	// A plain `ref` passes on the window its source shows.
	// Without one the buffer is bound whole, so an offset that is left over is dropped:
	if (dst_target.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER
		&& src.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE_REGION
		&& !(options & ResourceCopyOptions::COPY_MASK)
		&& !dst_info->size)
	{
		dst_info->offset = 0;
	}

	SetOrDeferResource(state, dst_target, *dst_info);

	if (options & ResourceCopyOptions::SET_VIEWPORT)
		SetViewportFromResource(state, dst_info->resource);
}

void ResourceCopyOperation::CopyResourceToPool(CommandListState* state, const ResourceCopyInfo& src_info)
{
	CustomResourcePool* custom_resource_pool = dst.custom_resource_pool;

	for (size_t slot_index = 0; slot_index < custom_resource_pool->GetPoolSize(); ++slot_index)
	{
		// Force ring index usage to directly get custom resources from pool slots.
		ResourceCopyTarget element_target = target_of_element(custom_resource_pool->GetResource(static_cast<float>(slot_index), false, true, true));
		CopyResourceToTarget(state, element_target, src_info);
	}
}

// Resolves the element once: PoolFoo[random(4)] names another one each time it is evaluated.
void ResourceCopyOperation::ClearPoolElement(CommandListState* state)
{
	CustomResource* element = dst.GetCustomResource(state, true);

	// Without element_type_switch_reset, assigning a resource leaves the sound.
	if (sound_of_element(element))
		element->pool->SetSound(static_cast<float>(element->pool_index), true, nullptr);

	ResourceCopyTarget element_target = target_of_element(element);
	SetOrDeferResource(state, element_target, ResourceCopyInfo());
}

void ResourceCopyOperation::WarnNothingToCopy(CommandListState* state)
{
	COMMAND_LIST_LOG(state, "  the region has no data in the source buffer, nothing copied\n");

	if (warned_nothing_to_copy.exchange(true))
		return;

	const wstring &line = log_line ? *log_line : ini_line;
	LogOverlayW(LOG_WARNING, L"The region to copy has no data in the source buffer, so nothing is copied\n - [%ls]\n", line.c_str());
}

void ResourceCopyOperation::WarnReadOnlyThis(const CommandListState* state) const
{
	if (warned_read_only_this.exchange(true))
		return;

	const wchar_t* target = state->this_target ? L"a src- slot" : L"the target of a clear call";
	LogOverlayW(LOG_WARNING, L"\"this\" is %ls here, which is read-only, so the assignment does nothing\n - [%ls]\n", target, ini_line.c_str());
}

void ResourceCopyOperation::SetOrDeferResource(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& binding) const
{
	if (dst_target.IsReadOnlyThis(state))
		WarnReadOnlyThis(state);

	if (!deferred) {
		dst_target.SetResource(state, binding);
		return;
	}

	// Inside a slot range the slot is set once with the rest of the range,
	// so the binding is handed back with references of its own for the range:
	if (binding.resource)
		binding.resource->AddRef();
	if (binding.view)
		binding.view->AddRef();
	deferred->resource = binding.resource;
	deferred->view = binding.view;
	deferred->offset = binding.offset;
	deferred->size = binding.size;
	deferred->uav_counter = binding.uav_counter;
	deferred->assigned = true;
}

// Only pool elements take a sound. A sound has no resource to copy, so every copy option links it.
bool ResourceCopyOperation::LinkSound(CommandListState* state, xxmi::BackendObject* sound)
{
	if (!sound)
		return false;

	COMMAND_LIST_LOG(state, "  linking the sound of the source\n");
	dst.SetPoolSound(state, sound);
	invalidate_resolved_resources(state);

	return true;
}

// Only the destinations that merely record a binding or fill a resource can leave the binds pending.
// Any other one may bind an output over a resource a pending view reads, or change the viewport.
void ResourceCopyOperation::finalise()
{
	keeps_binds = false;

	if (options & ResourceCopyOptions::SET_VIEWPORT)
		return;

	switch (dst.spec.type) {
		case ResourceCopyTargetType::SHADER_RESOURCE:
		case ResourceCopyTargetType::CONSTANT_BUFFER:
		case ResourceCopyTargetType::CUSTOM_RESOURCE:
		case ResourceCopyTargetType::VERTEX_BUFFER:
		case ResourceCopyTargetType::INDEX_BUFFER:
			keeps_binds = true;
	}
}

void ResourceCopyOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (src.spec.type == ResourceCopyTargetType::EMPTY) {
		if (names_pool_element(dst))
			ClearPoolElement(state);
		else
			SetOrDeferResource(state, dst, ResourceCopyInfo());

		return;
	}

	const bool takes_sounds = names_pool_element(dst) || dst.spec.type == ResourceCopyTargetType::POOL;

	// Matched once: the entry is what gets loaded, bound and referenced, as if it had been named on the right side.
	const xxmi::core::FilterPoolEntry* entry = src.spec.pool_match ? src.MatchPoolEntry(state) : nullptr;
	if (takes_sounds && LinkSound(state, static_cast<xxmi::BackendObject*>(xxmi::core::FilterPoolEntries::SoundToRead(entry))))
		return;

	CustomResource* matched = static_cast<CustomResource*>(xxmi::core::FilterPoolEntries::ResourceToRead(entry));
	if (src.spec.pool_match && !matched) {
		COMMAND_LIST_LOG(state, "  no resource matched, nothing assigned\n");
		return;
	}

	if (src.spec.IsGameBindingMatch() && !src.GetResourceMatch(state)) {
		COMMAND_LIST_LOG(state, "  the game's resource does not match, nothing assigned\n");
		return;
	}

	ResourceCopyInfo src_info;

	const bool named = names_pool_element(src);
	CustomResource *named_element = src.spec.pool_match ? matched : (named ? src.GetCustomResource(state) : nullptr);

	if (takes_sounds && LinkSound(state, sound_of_element(named_element)))
		return;

	// A named element that resolved to null is a null source, as GetResource would find it:
	// asking it again would evaluate the index a second time.
	if (!named || named_element)
		src_info.resource = src.GetResource(state, &src_info, (options & ResourceCopyOptions::REFERENCE) ? &dst : nullptr, named_element);

	if (pool_source_pending(named_element)) {
		COMMAND_LIST_LOG(state, "  Source is still loading, keeping the destination\n");
		release_source_info(src_info);
		return;
	}

	CopyResolvedSource(state, src_info);
}

void release_source_info(const ResourceCopyInfo &src_info)
{
	if (src_info.view)
		src_info.view->Release();

	if (src_info.resource)
		src_info.resource->Release();
}

void ResourceCopyOperation::CopyResolvedSource(CommandListState *state, const ResourceCopyInfo &src_info)
{
	switch (dst.spec.type)
	{
	case ResourceCopyTargetType::POOL:
		CopyResourceToPool(state, src_info);
		break;

	default:
		CopyResourceToResource(state, src_info);
		break;
	}

	release_source_info(src_info);
}

template <typename ResourceType,
	 typename DescType,
	HRESULT (__stdcall ID3D11Device::*CreateResource)(THIS_
	      const DescType *pDesc,
	      const D3D11_SUBRESOURCE_DATA *pInitialData,
	      ResourceType **ppTexture)
	>
static ResourceType* GetResourceFromPool(
		wstring *ini_line,
		ResourceType *src_resource,
		ResourceType *dst_resource,
		ResourcePool *resource_pool,
		CommandListState *state,
		DescType *desc)
{
	ResourceType *resource = nullptr;
	DescType old_desc;
	uint32_t hash;
	size_t size;
	HRESULT hr;
	ResourcePoolCache::iterator pool_i;
	const ID3D11Device *old_device = nullptr;

	// We don't want to use the CalTexture2D/3DDescHash functions,
	// because the resolution override could produce the same hash for distinct texture descriptions.
	// This hash isn't exposed to the user, so doesn't matter what we use - just has to be fast.
	hash = crc32c_hw(0, desc, sizeof(DescType));

	pool_i = Profiling::lookup_map(resource_pool->cache, hash, &Profiling::resource_pool_lookup_overhead);
	if (pool_i != resource_pool->cache.end()) {
		resource = static_cast<ResourceType*>(pool_i->second.first);
		old_device = pool_i->second.second;
		if (!resource)
			return nullptr;

		if (old_device == state->mOrigDevice1) {
			if (resource == dst_resource)
				return nullptr;

			LogDebug("Switching cached resource %S\n", ini_line->c_str());
			Profiling::resource_pool_swaps++;
			resource->AddRef();
			return resource;
		}

		LogInfo("Device mismatch, discarding %S from resource pool\n", ini_line->c_str());
		resource_pool->cache.erase(pool_i);
		resource->Release();
	}

	LogInfo("Creating cached resource %S\n", ini_line->c_str());
	Profiling::resources_created++;

	hr = (state->mOrigDevice1->*CreateResource)(desc, nullptr, &resource);
	if (FAILED(hr)) {
		LogInfo("Resource copy failed %S: %S\n", ini_line->c_str(), DescribeHresult(hr).c_str());
		LogResourceDesc(desc);
		src_resource->GetDesc(&old_desc);
		LogInfo("Original resource was:\n");
		LogResourceDesc(&old_desc);

		// Prevent further attempts:
		resource_pool->emplace(hash, nullptr, nullptr);

		return nullptr;
	}
	resource_pool->emplace(hash, resource, state->mOrigDevice1);
	size = resource_pool->cache.size();
	if (size > 1)
		LogInfo("  NOTICE: cache now contains %Ii resources\n", size);

	LogDebugResourceDesc(desc);
	return resource;
}

static bool IsConversionToStructuredBufferRequired(const ID3D11View *view, UINT stride,
		UINT offset, DXGI_FORMAT format, D3D11_BIND_FLAG bind_flags)
{
	// If we are copying a vertex buffer into a shader resource we need to convert it into a structured buffer,
	// which requires a flag set when creating the new resource as well as changes in the view.
	//
	// This function tries to detect this situation without explicitly checking that the source was a vertex buffer - that way,
	// similar situations should work as well, such as when using an intermediate resource.

	// If we are copying from a resource that had a view we will use it's description to work out what we need to do
	// (or we will, once I write that code)
	if (view)
		return false;

	// If we know the format there's no need to be structured
	if (format != DXGI_FORMAT_UNKNOWN)
		return false;

	// We need to know the stride to be structured:
	if (stride == 0)
		return false;

	// Structured buffers only make sense for certain views:
	return !!(bind_flags & (D3D11_BIND_SHADER_RESOURCE |
			D3D11_BIND_RENDER_TARGET |
			D3D11_BIND_DEPTH_STENCIL |
			D3D11_BIND_UNORDERED_ACCESS));
}

static ID3D11Buffer *RecreateCompatibleBuffer(
		wstring *ini_line,
		const ResourceCopyTarget *src, // May be nullptr
		ResourceCopyTarget *dst, // May be nullptr
		ID3D11Buffer *src_resource,
		ID3D11Buffer *dst_resource,
		ResourcePool *resource_pool,
		ID3D11View *src_view,
		D3D11_BIND_FLAG bind_flags,
		D3D11_RESOURCE_MISC_FLAG misc_flags,
		CommandListState *state,
		UINT stride,
		UINT offset,
		DXGI_FORMAT format,
		UINT *buf_src_size,
		UINT *buf_dst_size)
{
	D3D11_BUFFER_DESC new_desc;
	const ID3D11Buffer *buffer = nullptr;

	// Preserve an explicitly requested copy size before the compatibility logic below adjusts the destination size.
	// Zero means use the default size.
	UINT dst_size = *buf_dst_size;

	src_resource->GetDesc(&new_desc);
	new_desc.BindFlags = bind_flags;
	// We reuse the misc flags from the source,
	// which has worked fairly well for the most part with maybe one or two exceptions.
	// We can always clear incompatible flags and allow an override if necessary:
	new_desc.MiscFlags = new_desc.MiscFlags | misc_flags;

	// Raw view misc flag can only be used with SRVs or UAVs
	if (!(new_desc.BindFlags & (D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS)))
		new_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;

	if (dst && dst->spec.type == ResourceCopyTargetType::CPU) {
		new_desc.Usage = D3D11_USAGE_STAGING;
		new_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	} else {
		new_desc.Usage = D3D11_USAGE_DEFAULT;
		new_desc.CPUAccessFlags = 0;
	}

	const bool src_is_cb = src && src->spec.type == ResourceCopyTargetType::CONSTANT_BUFFER;

	// SetConstantBuffers1 can expose a subrange of a larger backing buffer.
	// Use the visible range as the default destination size,
	// but retain the backing buffer's full size in buf_src_size for source-bound calculations.
	// An explicit copy size is preserved separately in dst_size.
	if (src_is_cb && *buf_src_size) {
		*buf_dst_size = *buf_src_size;
		*buf_src_size = new_desc.ByteWidth;
		new_desc.ByteWidth = *buf_dst_size;
	}

	// Constant-buffer handling above may reduce new_desc.ByteWidth to the currently bound range,
	// while buf_src_size retains the backing-buffer size.
	UINT max_dst_size = new_desc.ByteWidth;
	if (src_is_cb && *buf_src_size)
		max_dst_size = std::max(max_dst_size, *buf_src_size);

	if (dst_size > 0) {
		// Preserve the requested copy length up to the available buffer extent.
		// Do not truncate it to the visible constant-buffer range.
		dst_size = std::min(dst_size, max_dst_size);
	} else {
		dst_size = new_desc.ByteWidth;
	}

	if (bind_flags & D3D11_BIND_CONSTANT_BUFFER)
	{
		// Constant buffers have additional limitations.
		// The size must be a multiple of 16, so round up if necessary,
		// and it cannot be larger than 4096 x 4 component x 4 byte constants.
		dst_size = (dst_size + 15) & ~0xf;
		dst_size = std::min(dst_size, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16u);

		// Constant buffers cannot be structured, so clear that flag and the stride that came with it.
		// D3D11 ignores a stride without the flag,
		// but GetResourceStride() (`->stride`) and FillInMissingInfo() both read it back out of the buffer description,
		// and would report the source's element size for a buffer that is no longer made of elements:
		new_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
		new_desc.StructureByteStride = 0;
	}
	else if (src_is_cb)
	{
		// Optimize away the checks below.
	}
	else if (IsConversionToStructuredBufferRequired(src_view, stride, offset, format, bind_flags))
	{
		new_desc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
		new_desc.StructureByteStride = stride;

		// A structured buffer needs to be a multiple of it's stride,
		// which may not be the case if we're converting a buffer to one.
		// Round it down:
		dst_size = dst_size / stride * stride;
	}
	else if (offset)
	{
		// No source view but we do have an offset - use the region copy to knock out the offset.
		// We can probably assume the original resource met all the size and alignment constraints,
		// so we shouldn't need to resize it.
		if (src_view)
			offset = 0;
	}

	// If the size of the new resource doesn't match the old or there is an offset we will have to perform a region copy instead of a regular copy:
	if (offset || dst_size != new_desc.ByteWidth)
	{
		// It might be temping to take the offset into account here and make the buffer only as large as it need to be,
		// but it's possible that the source offset might change much more often than the source buffer
		// (just a guess), which could potentially lead us to constantly recreating the destination buffer.
		*buf_dst_size = dst_size;
		new_desc.ByteWidth = dst_size;
	}

	if (dst && dst->spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE) {
		CustomResource* dst_custom_resource = dst->GetCustomResource(state, true);
		dst_custom_resource->OverrideBufferDesc(&new_desc);
	}

	return GetResourceFromPool<ID3D11Buffer, D3D11_BUFFER_DESC, &ID3D11Device::CreateBuffer>
		(ini_line, src_resource, dst_resource, resource_pool, state, &new_desc);
}

static DXGI_FORMAT MakeTypeless(DXGI_FORMAT fmt)
{
	switch(fmt)
	{
		case DXGI_FORMAT_R32G32B32A32_FLOAT:
		case DXGI_FORMAT_R32G32B32A32_UINT:
		case DXGI_FORMAT_R32G32B32A32_SINT:
			return DXGI_FORMAT_R32G32B32A32_TYPELESS;

		case DXGI_FORMAT_R32G32B32_FLOAT:
		case DXGI_FORMAT_R32G32B32_UINT:
		case DXGI_FORMAT_R32G32B32_SINT:
			return DXGI_FORMAT_R32G32B32_TYPELESS;

		case DXGI_FORMAT_R16G16B16A16_FLOAT:
		case DXGI_FORMAT_R16G16B16A16_UNORM:
		case DXGI_FORMAT_R16G16B16A16_UINT:
		case DXGI_FORMAT_R16G16B16A16_SNORM:
		case DXGI_FORMAT_R16G16B16A16_SINT:
			return DXGI_FORMAT_R16G16B16A16_TYPELESS;

		case DXGI_FORMAT_R32G32_FLOAT:
		case DXGI_FORMAT_R32G32_UINT:
		case DXGI_FORMAT_R32G32_SINT:
			return DXGI_FORMAT_R32G32_TYPELESS;

		case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
		case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
		case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
			return DXGI_FORMAT_R32G8X24_TYPELESS;

		case DXGI_FORMAT_R10G10B10A2_UNORM:
		case DXGI_FORMAT_R10G10B10A2_UINT:
			return DXGI_FORMAT_R10G10B10A2_TYPELESS;

		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
		case DXGI_FORMAT_R8G8B8A8_UINT:
		case DXGI_FORMAT_R8G8B8A8_SNORM:
		case DXGI_FORMAT_R8G8B8A8_SINT:
			return DXGI_FORMAT_R8G8B8A8_TYPELESS;

		case DXGI_FORMAT_R16G16_FLOAT:
		case DXGI_FORMAT_R16G16_UNORM:
		case DXGI_FORMAT_R16G16_UINT:
		case DXGI_FORMAT_R16G16_SNORM:
		case DXGI_FORMAT_R16G16_SINT:
			return DXGI_FORMAT_R16G16_TYPELESS;

		case DXGI_FORMAT_D32_FLOAT:
		case DXGI_FORMAT_R32_FLOAT:
		case DXGI_FORMAT_R32_UINT:
		case DXGI_FORMAT_R32_SINT:
			return DXGI_FORMAT_R32_TYPELESS;

		case DXGI_FORMAT_D24_UNORM_S8_UINT:
		case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
		case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
			return DXGI_FORMAT_R24G8_TYPELESS;

		case DXGI_FORMAT_R8G8_UNORM:
		case DXGI_FORMAT_R8G8_UINT:
		case DXGI_FORMAT_R8G8_SNORM:
		case DXGI_FORMAT_R8G8_SINT:
			return DXGI_FORMAT_R8G8_TYPELESS;

		case DXGI_FORMAT_R16_FLOAT:
		case DXGI_FORMAT_D16_UNORM:
		case DXGI_FORMAT_R16_UNORM:
		case DXGI_FORMAT_R16_UINT:
		case DXGI_FORMAT_R16_SNORM:
		case DXGI_FORMAT_R16_SINT:
			return DXGI_FORMAT_R16_TYPELESS;

		case DXGI_FORMAT_R8_UNORM:
		case DXGI_FORMAT_R8_UINT:
		case DXGI_FORMAT_R8_SNORM:
		case DXGI_FORMAT_R8_SINT:
			return DXGI_FORMAT_R8_TYPELESS;

		case DXGI_FORMAT_BC1_UNORM:
		case DXGI_FORMAT_BC1_UNORM_SRGB:
			return DXGI_FORMAT_BC1_TYPELESS;

		case DXGI_FORMAT_BC2_UNORM:
		case DXGI_FORMAT_BC2_UNORM_SRGB:
			return DXGI_FORMAT_BC2_TYPELESS;

		case DXGI_FORMAT_BC3_UNORM:
		case DXGI_FORMAT_BC3_UNORM_SRGB:
			return DXGI_FORMAT_BC3_TYPELESS;

		case DXGI_FORMAT_BC4_UNORM:
		case DXGI_FORMAT_BC4_SNORM:
			return DXGI_FORMAT_BC4_TYPELESS;

		case DXGI_FORMAT_BC5_UNORM:
		case DXGI_FORMAT_BC5_SNORM:
			return DXGI_FORMAT_BC5_TYPELESS;

		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
			return DXGI_FORMAT_B8G8R8A8_TYPELESS;

		case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
			return DXGI_FORMAT_B8G8R8X8_TYPELESS;

		case DXGI_FORMAT_BC6H_UF16:
		case DXGI_FORMAT_BC6H_SF16:
			return DXGI_FORMAT_BC6H_TYPELESS;

		case DXGI_FORMAT_BC7_UNORM:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			return DXGI_FORMAT_BC7_TYPELESS;

		case DXGI_FORMAT_R11G11B10_FLOAT:
		default:
			return fmt;
	}
}

// MSAA resolving only makes sense for Texture2D types, and the SampleDesc entry only exists in those.
// Use template specialisation,
// so we don't have to duplicate the entire RecreateCompatibleTexture() routine for such a small difference.
template <typename DescType>
static void Texture2DDescResolveMSAA(DescType *desc) {}
template <>
static void Texture2DDescResolveMSAA(D3D11_TEXTURE2D_DESC *desc)
{
	desc->SampleDesc.Count = 1;
	desc->SampleDesc.Quality = 0;
}

template <typename ResourceType,
	 typename DescType,
	HRESULT (__stdcall ID3D11Device::*CreateTexture)(THIS_
	      const DescType *pDesc,
	      const D3D11_SUBRESOURCE_DATA *pInitialData,
	      ResourceType **ppTexture)
	>
static ResourceType* RecreateCompatibleTexture(
		wstring *ini_line,
		ResourceCopyTarget *dst, // May be nullptr
		ResourceType *src_resource,
		ResourceType *dst_resource,
		ResourcePool *resource_pool,
		D3D11_BIND_FLAG bind_flags,
		CommandListState *state,
		ResourceCopyOptions options)
{
	DescType new_desc;

	src_resource->GetDesc(&new_desc);
	new_desc.BindFlags = bind_flags;

	if (dst && dst->spec.type == ResourceCopyTargetType::CPU) {
		new_desc.Usage = D3D11_USAGE_STAGING;
		new_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	} else {
		new_desc.Usage = D3D11_USAGE_DEFAULT;
		new_desc.CPUAccessFlags = 0;
	}

	// New strategy - we make the new resources typeless whenever possible and will fill the type back in in the view instead.
	// This gives us more flexibility with depth/stencil formats,
	// which need different types depending on where they are bound in the pipeline.
	// This also helps with certain MSAA resources that may not be possible to create if we change the type to a R*X* format.
	new_desc.Format = MakeTypeless(new_desc.Format);

	// TODO: reverse_blit might need to imply resolve_msaa:
	if (options & ResourceCopyOptions::RESOLVE_MSAA)
		Texture2DDescResolveMSAA(&new_desc);

	// XXX: Any changes needed in new_desc.MiscFlags?
	//
	// D3D11_RESOURCE_MISC_GENERATE_MIPS requires specific bind flags (both shader resource AND render target must be set) and might prevent us from creating the resource otherwise.
	// Since we don't need to generate mip-maps just clear it out:
	new_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;

	if (dst && dst->spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE) {
		const CustomResource* dst_custom_resource = dst->GetCustomResource(state);
		dst_custom_resource->OverrideTexDesc(&new_desc);
	}

	return GetResourceFromPool<ResourceType, DescType, CreateTexture>
		(ini_line, src_resource, dst_resource, resource_pool, state, &new_desc);
}

void RecreateCompatibleResource(
		wstring *ini_line,
		const ResourceCopyTarget *src, // May be nullptr
		ResourceCopyTarget *dst, // May be nullptr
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
		UINT *buf_dst_size)
{
	D3D11_RESOURCE_DIMENSION src_dimension;
	D3D11_BIND_FLAG bind_flags = static_cast<D3D11_BIND_FLAG>(0);
	D3D11_RESOURCE_MISC_FLAG misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(0);
	ID3D11Resource *res = nullptr;
	const bool restore_create_mode = false;

	if (dst)
		bind_flags = dst->BindFlags(state, &misc_flags);

	LockResourceCreationMode();

	src_resource->GetType(&src_dimension);
	switch (src_dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			res = RecreateCompatibleBuffer(ini_line, src, dst, static_cast<ID3D11Buffer*>(src_resource), static_cast<ID3D11Buffer*>(*dst_resource),
				resource_pool, src_view, bind_flags, misc_flags, state, stride, offset, format, buf_src_size, buf_dst_size);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			res = RecreateCompatibleTexture<ID3D11Texture1D, D3D11_TEXTURE1D_DESC, &ID3D11Device::CreateTexture1D>
				(ini_line, dst, static_cast<ID3D11Texture1D*>(src_resource), static_cast<ID3D11Texture1D*>(*dst_resource), resource_pool,
				 bind_flags, state, options);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			res = RecreateCompatibleTexture<ID3D11Texture2D, D3D11_TEXTURE2D_DESC, &ID3D11Device::CreateTexture2D>
				(ini_line, dst, static_cast<ID3D11Texture2D*>(src_resource), static_cast<ID3D11Texture2D*>(*dst_resource), resource_pool,
				 bind_flags, state,options);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			res = RecreateCompatibleTexture<ID3D11Texture3D, D3D11_TEXTURE3D_DESC, &ID3D11Device::CreateTexture3D>
				(ini_line, dst, static_cast<ID3D11Texture3D*>(src_resource), static_cast<ID3D11Texture3D*>(*dst_resource), resource_pool,
				 bind_flags, state, options);
			break;
	}

	UnlockResourceCreationMode();

	if (res) {
		if (*dst_resource)
			(*dst_resource)->Release();
		if (dst_view && *dst_view)
			(*dst_view)->Release();

		*dst_resource = res;
		if (dst_view)
			*dst_view = nullptr;
	}
}

ID3D11View* CreateCompatibleView(const ResourceCopyTarget *dst, ID3D11Resource *resource,
		CommandListState *state, const ResourceCopyInfo &info, ResourceCopyOptions options)
{
	switch (dst->spec.type) {
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return _CreateCompatibleView<ID3D11ShaderResourceView,
			       D3D11_SHADER_RESOURCE_VIEW_DESC,
			       &ID3D11Device::CreateShaderResourceView>
				       (resource, state, info, options);
		case ResourceCopyTargetType::RENDER_TARGET:
			return _CreateCompatibleView<ID3D11RenderTargetView,
			       D3D11_RENDER_TARGET_VIEW_DESC,
			       &ID3D11Device::CreateRenderTargetView>
				       (resource, state, info, options);
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
			return _CreateCompatibleView<ID3D11DepthStencilView,
			       D3D11_DEPTH_STENCIL_VIEW_DESC,
			       &ID3D11Device::CreateDepthStencilView>
				       (resource, state, info, options);
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return _CreateCompatibleView<ID3D11UnorderedAccessView,
			       D3D11_UNORDERED_ACCESS_VIEW_DESC,
			       &ID3D11Device::CreateUnorderedAccessView>
				       (resource, state, info, options);
		case ResourceCopyTargetType::THIS_RESOURCE:
			if (state->this_target)
				return CreateCompatibleView(state->this_target, resource, state, info, options);
			break;
	}
	return nullptr;
}

static DXGI_FORMAT MakeDSVFormat(DXGI_FORMAT fmt)
{
	switch(fmt)
	{
		case DXGI_FORMAT_R32G8X24_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
		case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
		case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
			return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;

		case DXGI_FORMAT_R32_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT:
		case DXGI_FORMAT_R32_FLOAT:
			return DXGI_FORMAT_D32_FLOAT;

		case DXGI_FORMAT_R24G8_TYPELESS:
		case DXGI_FORMAT_D24_UNORM_S8_UINT:
		case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
		case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
			return DXGI_FORMAT_D24_UNORM_S8_UINT;

		case DXGI_FORMAT_R16_TYPELESS:
		case DXGI_FORMAT_D16_UNORM:
		case DXGI_FORMAT_R16_UNORM:
			return DXGI_FORMAT_D16_UNORM;

		default:
			return EnsureNotTypeless(fmt);
	}
}

static DXGI_FORMAT MakeNonDSVFormat(DXGI_FORMAT fmt)
{
	// TODO: Add a keyword to return the stencil side of a combined
	// depth/stencil resource instead of the depth side
	switch(fmt)
	{
		case DXGI_FORMAT_R32G8X24_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
		case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
		case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
			return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;

		case DXGI_FORMAT_R32_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT:
		case DXGI_FORMAT_R32_FLOAT:
			return DXGI_FORMAT_R32_FLOAT;

		case DXGI_FORMAT_R24G8_TYPELESS:
		case DXGI_FORMAT_D24_UNORM_S8_UINT:
		case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
		case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
			return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;

		case DXGI_FORMAT_R16_TYPELESS:
		case DXGI_FORMAT_D16_UNORM:
		case DXGI_FORMAT_R16_UNORM:
			return DXGI_FORMAT_R16_UNORM;

		default:
			return EnsureNotTypeless(fmt);
	}
}

template <typename DescType>
static void FillOutBufferDescCommon(DescType *desc, UINT stride,
		UINT offset, DXGI_FORMAT format, UINT buf_src_size)
{
	// The documentation on the buffer part of the description is misleading.
	//
	// There are two unions with two possible parameters each which are documented in MSDN,
	// but DX11 never uses ElementWidth
	// (which is determined by either the format, or buffer's StructureByteStride), only NumElements.
	//
	// My reading of FirstElement/ElementOffset sound like they are the same thing,
	// but one is in bytes and the other is in elements - only the names seem backwards compared to the description in the documentation.
	// Research suggests DX11 only uses multiples of the element size (since it's a union,
	// it shouldn't matter which name we use).
	//
	// XXX: At the moment we are relying on the region copy to have knocked out the offset for us.
	// We could alternatively do it here (and the below should work),
	// but we would need to create a new view every time the offset changes.
	//
	// Possible TODO: Handle vertex/index buffers with "first vertex/index" here?
	// These can now be accessed via command list expression and passed through ini params,
	// so a fix can handle them that way,
	// and any change here would need careful consideration as to backwards compatibility.
	if (stride) {
		// For typed buffer views, the view element size is determined by the DXGI format,
		// not by the buffer's original vertex/structure stride.
		// NumElements must therefore be computed using the format size whenever a typed format is specified.
		//
		// Example:
		//   format = R32_FLOAT
		//   buffer stride = 12 buffer size = 1200
		//
		// The view exposes 1200 / 4 = 300 elements, since each view element is one 32-bit float.
		if (format != static_cast<DXGI_FORMAT>(-1) && format != DXGI_FORMAT_UNKNOWN) {
			stride = dxgi_format_size(format);
		}
		desc->FirstElement = offset / stride;
		desc->NumElements = (buf_src_size - offset) / stride;
	} else {
		desc->FirstElement = 0;
		desc->NumElements = 1;
	}
}

static bool requires_raw_view(ID3D11Buffer *buf, DXGI_FORMAT format)
{
	D3D11_BUFFER_DESC buf_desc;

	buf->GetDesc(&buf_desc);
	if (!(buf_desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS))
		return false;

	// The buffer allows raw views, but that doesn't forbid other access. However, other non-structured access
	// (structured cannot have the above flag) requires us to know the data format,
	// so if we don't know the data type than raw access is the only remaining option:
	switch (format) {
		case DXGI_FORMAT_UNKNOWN:
		case DXGI_FORMAT_R32_TYPELESS:
			return true;
	}

	return false;
}

D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutBufferDesc(ID3D11Buffer *buf,
		D3D11_SHADER_RESOURCE_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options)
{
	if (options & ResourceCopyOptions::RAW_VIEW || requires_raw_view(buf, desc->Format)) {
               desc->ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
               desc->BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
	       // Although not specified in MSDN, raw views in SRVs appear to require the R32_TYPELESS format
	       // (MSDN does specify this requirement for raw UAVs) and fail if any other format is specified.
	       // The only curiosity here is that they are described as being accessible in 1-4 channels,
	       // seeming to imply that formats like R32G32B32A32_TYPELESS should also work, but they don't:
	       desc->Format = DXGI_FORMAT_R32_TYPELESS;
	       stride = 4;
	       FillOutBufferDescCommon<D3D11_BUFFEREX_SRV>(&desc->BufferEx, stride, offset, desc->Format, buf_src_size);
	} else {
		desc->ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
		FillOutBufferDescCommon<D3D11_BUFFER_SRV>(&desc->Buffer, stride, offset, desc->Format, buf_src_size);
	}
	return desc;
}
D3D11_RENDER_TARGET_VIEW_DESC* FillOutBufferDesc(const ID3D11Buffer *buf,
		D3D11_RENDER_TARGET_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options)
{
	desc->ViewDimension = D3D11_RTV_DIMENSION_BUFFER;

	FillOutBufferDescCommon<D3D11_BUFFER_RTV>(&desc->Buffer, stride, offset, desc->Format, buf_src_size);
	return desc;
}
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutBufferDesc(ID3D11Buffer *buf,
		D3D11_UNORDERED_ACCESS_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options)
{
	desc->ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
	desc->Buffer.Flags = 0;

	if (options & ResourceCopyOptions::RAW_VIEW || requires_raw_view(buf, desc->Format)) {
		desc->Buffer.Flags |= D3D11_BUFFER_UAV_FLAG_RAW;
		desc->Format = DXGI_FORMAT_R32_TYPELESS;
		stride = 4;
	}
	// TODO Support buffer UAV flags for append and counter buffers.

	FillOutBufferDescCommon<D3D11_BUFFER_UAV>(&desc->Buffer, stride, offset, desc->Format, buf_src_size);
	return desc;
}
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutBufferDesc(const ID3D11Buffer *buf,
		const D3D11_DEPTH_STENCIL_VIEW_DESC *desc, UINT stride,
		UINT offset, UINT buf_src_size, ResourceCopyOptions options)
{
	// Depth views don't support buffers:
	return nullptr;
}

// This is a hell of a lot of duplicated code,
// mostly thanks to DX using different names for the same thing in a slightly different type,
// and pretty much all this is only needed for depth/stencil format conversions.
// It would be nice to refactor this somehow.
// TODO: For now we are creating a view of the entire resource,
// but it would make sense to use information from the source view if available instead.
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex1DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->ArraySize == 1) {
		view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE1D;
		view_desc->Texture1D.MostDetailedMip = 0;
		view_desc->Texture1D.MipLevels = -1;
	} else {
		view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE1DARRAY;
		view_desc->Texture1DArray.MostDetailedMip = 0;
		view_desc->Texture1DArray.MipLevels = -1;
		view_desc->Texture1DArray.FirstArraySlice = 0;
		view_desc->Texture1DArray.ArraySize = resource_desc->ArraySize;
	}

	return view_desc;
}
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex1DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->ArraySize == 1) {
		view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE1D;
		view_desc->Texture1D.MipSlice = 0;
	} else {
		view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE1DARRAY;
		view_desc->Texture1DArray.MipSlice = 0;
		view_desc->Texture1DArray.FirstArraySlice = 0;
		view_desc->Texture1DArray.ArraySize = resource_desc->ArraySize;
	}

	return view_desc;
}
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex1DDesc(
		D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeDSVFormat(format);

	if (resource_desc->ArraySize == 1) {
		view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE1D;
		view_desc->Texture1D.MipSlice = 0;
	} else {
		view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE1DARRAY;
		view_desc->Texture1DArray.MipSlice = 0;
		view_desc->Texture1DArray.FirstArraySlice = 0;
		view_desc->Texture1DArray.ArraySize = resource_desc->ArraySize;
	}

	return view_desc;
}
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex1DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		const D3D11_TEXTURE1D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->ArraySize == 1) {
		view_desc->ViewDimension = D3D11_UAV_DIMENSION_TEXTURE1D;
		view_desc->Texture1D.MipSlice = 0;
	} else {
		view_desc->ViewDimension = D3D11_UAV_DIMENSION_TEXTURE1DARRAY;
		view_desc->Texture1DArray.MipSlice = 0;
		view_desc->Texture1DArray.FirstArraySlice = 0;
		view_desc->Texture1DArray.ArraySize = resource_desc->ArraySize;
	}

	return view_desc;
}
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex2DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
			view_desc->TextureCube.MostDetailedMip = 0;
			view_desc->TextureCube.MipLevels = -1;
		} else {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
			view_desc->TextureCubeArray.MostDetailedMip = 0;
			view_desc->TextureCubeArray.MipLevels = -1;
			view_desc->TextureCubeArray.First2DArrayFace = 0; // FIXME: Get from original view
			view_desc->TextureCubeArray.NumCubes = resource_desc->ArraySize / 6;
		}
	} else if (resource_desc->SampleDesc.Count == 1) {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			view_desc->Texture2D.MostDetailedMip = 0;
			view_desc->Texture2D.MipLevels = -1;
		} else {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
			view_desc->Texture2DArray.MostDetailedMip = 0;
			view_desc->Texture2DArray.MipLevels = -1;
			view_desc->Texture2DArray.FirstArraySlice = 0;
			view_desc->Texture2DArray.ArraySize = resource_desc->ArraySize;
		}
	} else {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
		} else {
			view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY;
			view_desc->Texture2DMSArray.FirstArraySlice = 0;
			view_desc->Texture2DMSArray.ArraySize = resource_desc->ArraySize;
		}
	}

	return view_desc;
}
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex2DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->SampleDesc.Count == 1) {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
			view_desc->Texture2D.MipSlice = 0;
		} else {
			view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
			view_desc->Texture2DArray.MipSlice = 0;
			view_desc->Texture2DArray.FirstArraySlice = 0;
			view_desc->Texture2DArray.ArraySize = resource_desc->ArraySize;
		}
	} else {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
		} else {
			view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY;
			view_desc->Texture2DMSArray.FirstArraySlice = 0;
			view_desc->Texture2DMSArray.ArraySize = resource_desc->ArraySize;
		}
	}

	return view_desc;
}
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex2DDesc(
		D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeDSVFormat(format);
	view_desc->Flags = 0; // TODO: Fill in from old view, and add keyword to override

	if (resource_desc->SampleDesc.Count == 1) {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
			view_desc->Texture2D.MipSlice = 0;
		} else {
			view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
			view_desc->Texture2DArray.MipSlice = 0;
			view_desc->Texture2DArray.FirstArraySlice = 0;
			view_desc->Texture2DArray.ArraySize = resource_desc->ArraySize;
		}
	} else {
		if (resource_desc->ArraySize == 1) {
			view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
		} else {
			view_desc->ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY;
			view_desc->Texture2DMSArray.FirstArraySlice = 0;
			view_desc->Texture2DMSArray.ArraySize = resource_desc->ArraySize;
		}
	}

	return view_desc;
}
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex2DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		const D3D11_TEXTURE2D_DESC *resource_desc, DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	if (resource_desc->ArraySize == 1) {
		view_desc->ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		view_desc->Texture2D.MipSlice = 0;
	} else {
		view_desc->ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
		view_desc->Texture2DArray.MipSlice = 0;
		view_desc->Texture2DArray.FirstArraySlice = 0;
		view_desc->Texture2DArray.ArraySize = resource_desc->ArraySize;
	}

	return view_desc;
}
D3D11_SHADER_RESOURCE_VIEW_DESC* FillOutTex3DDesc(
		D3D11_SHADER_RESOURCE_VIEW_DESC *view_desc,
		DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	view_desc->ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
	view_desc->Texture3D.MostDetailedMip = 0;
	view_desc->Texture3D.MipLevels = -1;

	return view_desc;
}
D3D11_RENDER_TARGET_VIEW_DESC* FillOutTex3DDesc(
		D3D11_RENDER_TARGET_VIEW_DESC *view_desc,
		DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	view_desc->ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D;
	view_desc->Texture3D.MipSlice = 0;
	view_desc->Texture3D.FirstWSlice = 0;
	view_desc->Texture3D.WSize = -1;

	return view_desc;
}
D3D11_DEPTH_STENCIL_VIEW_DESC* FillOutTex3DDesc(
		const D3D11_DEPTH_STENCIL_VIEW_DESC *view_desc,
		DXGI_FORMAT format)
{
	// DSV cannot be a Texture3D

	return nullptr;
}
D3D11_UNORDERED_ACCESS_VIEW_DESC* FillOutTex3DDesc(
		D3D11_UNORDERED_ACCESS_VIEW_DESC *view_desc,
		DXGI_FORMAT format)
{
	view_desc->Format = MakeNonDSVFormat(format);

	view_desc->ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
	view_desc->Texture3D.MipSlice = 0;
	view_desc->Texture3D.FirstWSlice = 0;
	view_desc->Texture3D.WSize = -1;

	return view_desc;
}

static bool UAVSupportsFloatClear(ID3D11UnorderedAccessView *uav)
{
	D3D11_UNORDERED_ACCESS_VIEW_DESC desc;

	// UAVs can be cleared as a float if their format is a float,
	// snorm or unorm, otherwise the clear will fail silently.
	// I didn't include partially typed or block compressed formats in the below list because I doubt they would work
	// (but haven't checked).

	uav->GetDesc(&desc);

	switch (desc.Format) {
		case DXGI_FORMAT_UNKNOWN:
			// Common case
			return false;
		case DXGI_FORMAT_R32G32B32A32_FLOAT:
		case DXGI_FORMAT_R32G32B32_FLOAT:
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
		case DXGI_FORMAT_R16G16B16A16_UNORM:
		case DXGI_FORMAT_R16G16B16A16_SNORM:
		case DXGI_FORMAT_R32G32_FLOAT:
		case DXGI_FORMAT_R10G10B10A2_UNORM:
		case DXGI_FORMAT_R11G11B10_FLOAT:
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
		case DXGI_FORMAT_R8G8B8A8_SNORM:
		case DXGI_FORMAT_R16G16_FLOAT:
		case DXGI_FORMAT_R16G16_UNORM:
		case DXGI_FORMAT_R16G16_SNORM:
		case DXGI_FORMAT_D32_FLOAT:
		case DXGI_FORMAT_R32_FLOAT:
		case DXGI_FORMAT_R8G8_UNORM:
		case DXGI_FORMAT_R8G8_SNORM:
		case DXGI_FORMAT_R16_FLOAT:
		case DXGI_FORMAT_D16_UNORM:
		case DXGI_FORMAT_R16_UNORM:
		case DXGI_FORMAT_R16_SNORM:
		case DXGI_FORMAT_R8_UNORM:
		case DXGI_FORMAT_R8_SNORM:
		case DXGI_FORMAT_A8_UNORM:
		case DXGI_FORMAT_R1_UNORM:
		case DXGI_FORMAT_R8G8_B8G8_UNORM:
		case DXGI_FORMAT_G8R8_G8B8_UNORM:
		case DXGI_FORMAT_B5G6R5_UNORM:
		case DXGI_FORMAT_B5G5R5A1_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM:
		case DXGI_FORMAT_B8G8R8X8_UNORM:
		case DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
		case DXGI_FORMAT_B4G4R4A4_UNORM:
			return true;
		default:
			return false;
	}
}

ResourceStagingOperation::ResourceStagingOperation()
{
	dst.spec.type = ResourceCopyTargetType::CPU;
	options = ResourceCopyOptions::COPY;
	staging = false;
	ini_line = L"  Beginning transfer to CPU...";
}

HRESULT ResourceStagingOperation::map(CommandListState *state, D3D11_MAPPED_SUBRESOURCE *mapping)
{
	if (!cached_resource)
		return E_FAIL;

	return state->mOrigContext1->Map(cached_resource, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, mapping);
}

void ResourceStagingOperation::unmap(CommandListState *state)
{
	if (cached_resource)
		state->mOrigContext1->Unmap(cached_resource, 0);
}

UINT get_resource_bind_flags(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	ID3D11Buffer *buf = nullptr;
	ID3D11Texture1D *tex1d = nullptr;
	ID3D11Texture2D *tex2d = nullptr;
	ID3D11Texture3D *tex3d = nullptr;
	D3D11_BUFFER_DESC buf_desc;
	D3D11_TEXTURE1D_DESC tex1d_desc;
	D3D11_TEXTURE2D_DESC tex2d_desc;
	D3D11_TEXTURE3D_DESC tex3d_desc;

	resource->GetType(&dimension);

	switch (dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			buf = static_cast<ID3D11Buffer*>(resource);
			buf->GetDesc(&buf_desc);

			return buf_desc.BindFlags;
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			tex1d = static_cast<ID3D11Texture1D*>(resource);
			tex1d->GetDesc(&tex1d_desc);

			return tex1d_desc.BindFlags;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			tex2d = static_cast<ID3D11Texture2D*>(resource);
			tex2d->GetDesc(&tex2d_desc);

			return tex2d_desc.BindFlags;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			tex3d = static_cast<ID3D11Texture3D*>(resource);
			tex3d->GetDesc(&tex3d_desc);

			return tex3d_desc.BindFlags;
	}

	return 0;
}

ClearViewCommand::ClearViewCommand() :
	dsv_depth(0.0),
	dsv_stencil(0),
	clear_depth(false),
	clear_stencil(false),
	clear_uav_uint(false)
{
	memset(fval, 0, sizeof(fval));
	memset(uval, 0, sizeof(uval));
}

// info is by value: there was no view to describe the resource with,
// so the gaps are filled in here from the resource itself.
ID3D11View* ClearViewCommand::create_best_view(ID3D11Resource *resource, CommandListState *state, ResourceCopyInfo info) const
{
	UINT bind_flags;

	// FIXME: If a buffer can only be accessed via a raw view we may need
	// to handle that case here:
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	// We didn't get a view, so we will have to create one, but which type?
	// We will guess based on what the user specified and what bind flags the resource has.

	FillInMissingInfo(target.spec.type, resource, &info);

	// If the user specified "depth" and/or "stencil" they gave us the answer:
	if (clear_depth || clear_stencil) {
		return _CreateCompatibleView<ID3D11DepthStencilView,
		       D3D11_DEPTH_STENCIL_VIEW_DESC,
		       &ID3D11Device::CreateDepthStencilView>
			       (resource, state, info, options);
	}

	// If the user specified "int" or used a hex string,
	// then it must be a UAV and we must be doing an int clear on it:
	if (clear_uav_uint) {
		return _CreateCompatibleView<ID3D11UnorderedAccessView,
		       D3D11_UNORDERED_ACCESS_VIEW_DESC,
		       &ID3D11Device::CreateUnorderedAccessView>
			       (resource, state, info, options);
	}

	// Otherwise just make whatever view is compatible with the bind flags.
	// Since views may have multiple bind flags let's prioritise the more esoteric DSV and UAV before RTV on the theory that if they are available,
	// then we are more likely to want to use their clear methods.
	bind_flags = get_resource_bind_flags(resource);
	if (bind_flags & D3D11_BIND_DEPTH_STENCIL) {
		return _CreateCompatibleView<ID3D11DepthStencilView,
		       D3D11_DEPTH_STENCIL_VIEW_DESC,
		       &ID3D11Device::CreateDepthStencilView>
			       (resource, state, info, options);
	}
	if (bind_flags & D3D11_BIND_UNORDERED_ACCESS) {
		return _CreateCompatibleView<ID3D11UnorderedAccessView,
		       D3D11_UNORDERED_ACCESS_VIEW_DESC,
		       &ID3D11Device::CreateUnorderedAccessView>
			       (resource, state, info, options);
	}
	if (bind_flags & D3D11_BIND_RENDER_TARGET) {
		return _CreateCompatibleView<ID3D11RenderTargetView,
		       D3D11_RENDER_TARGET_VIEW_DESC,
		       &ID3D11Device::CreateRenderTargetView>
			       (resource, state, info, options);
	}
	// TODO: In DX 11.1 there is a generic clear routine, so SRVs might work?
	return nullptr;
}

void ClearViewCommand::WarnNotClearable() const
{
	if (warned_not_clearable.exchange(true))
		return;

	LogOverlayW(LOG_WARNING, L"Nothing is cleared: the target has no render target, depth stencil or unordered access view\n - [%ls]\n", ini_line.c_str());
}

void ClearViewCommand::clear_unknown_view(ID3D11View *view, CommandListState *state) const
{
	ID3D11RenderTargetView *rtv = nullptr;
	ID3D11DepthStencilView *dsv = nullptr;
	ID3D11UnorderedAccessView *uav = nullptr;

	// We have a view, but we don't know what kind of view it is. We could infer that from the target type,
	// but in the future CustomResource targets will return a cached view as well (they already have a view today,
	// but if you follow the logic closely you will realise we don't have any code paths that will decide to use it),
	// so to try to future proof this let's use QueryInterface() to see which interfaces the view supports to tell us what kind it is:
	view->QueryInterface(__uuidof(ID3D11RenderTargetView), reinterpret_cast<void**>(&rtv));
	view->QueryInterface(__uuidof(ID3D11DepthStencilView), reinterpret_cast<void**>(&dsv));
	view->QueryInterface(__uuidof(ID3D11UnorderedAccessView), reinterpret_cast<void**>(&uav));

	if (rtv) {
		COMMAND_LIST_LOG(state, "  clearing RTV\n");
		Profiling::views_cleared++;
		state->mOrigContext1->ClearRenderTargetView(rtv, fval);
		state->mContext->InvalidateViewWrites(rtv);
	}
	if (dsv) {
		D3D11_CLEAR_FLAG flags = static_cast<D3D11_CLEAR_FLAG>(0);
		COMMAND_LIST_LOG(state, "  clearing DSV\n");
		Profiling::views_cleared++;

		if (!clear_depth && !clear_stencil)
			flags = static_cast<D3D11_CLEAR_FLAG>(D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL);
		else
			flags = static_cast<D3D11_CLEAR_FLAG>((clear_depth ? D3D11_CLEAR_DEPTH : 0) | (clear_stencil ? D3D11_CLEAR_STENCIL : 0));

		state->mOrigContext1->ClearDepthStencilView(dsv, flags, dsv_depth, dsv_stencil);
	}
	if (uav) {
		// We can clear UAVs with either floats or uints, but which should we use?
		// The API call doesn't let us know if it failed,
		// and floats will only work with specific view formats,
		// so we try to predict if the float clear will pass unless the user specificially told us to use the int clear.
		if (clear_uav_uint || !UAVSupportsFloatClear(uav)) {
			COMMAND_LIST_LOG(state, "  clearing UAV (uint)\n");
			state->mOrigContext1->ClearUnorderedAccessViewUint(uav, uval);
		} else {
			COMMAND_LIST_LOG(state, "  clearing UAV (float)\n");
			state->mOrigContext1->ClearUnorderedAccessViewFloat(uav, fval);
		}
		state->mContext->InvalidateViewWrites(uav);
		Profiling::views_cleared++;
	}
	if (!rtv && !dsv && !uav) {
		COMMAND_LIST_LOG(state, "  view is not an RTV, DSV or UAV, nothing cleared\n");
		WarnNotClearable();
	}

	if (rtv)
		rtv->Release();
	if (dsv)
		dsv->Release();
	if (uav)
		uav->Release();
}

void ClearViewCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	ResourceCopyInfo info;
	ID3D11Resource *resource = nullptr;
	ID3D11View *view = nullptr;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	resource = target.GetResource(state, &info);
	view = info.view;
	if (!resource) {
		COMMAND_LIST_LOG(state, "  No resource to clear\n");
		return;
	}

	if (!view)
		view = create_best_view(resource, state, info);

	if (view) {
		clear_unknown_view(view, state);
	} else {
		COMMAND_LIST_LOG(state, "  No view and unable to create view to clear resource\n");
		WarnNotClearable();
	}

	if (resource)
		resource->Release();
	if (view)
		view->Release();
}
