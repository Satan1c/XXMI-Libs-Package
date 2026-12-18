// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/CacheReadTypes.h"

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


// Whether a source names a single pool element (PoolFoo[0], PoolFoo[$i]),
// which the caller resolves once so that GetResource does not evaluate the index again.
static bool names_pool_element(const ResourceCopyTarget &target)
{
	return target.custom_resource_pool && !target.IsRange() && target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE;
}


static void SetViewportFromResource(CommandListState *state, ID3D11Resource *resource)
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
			tex1d = (ID3D11Texture1D*)resource;
			tex1d->GetDesc(&tex1d_desc);
			viewport.Width = (float)tex1d_desc.Width;
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			tex2d = (ID3D11Texture2D*)resource;
			tex2d->GetDesc(&tex2d_desc);
			viewport.Width = (float)tex2d_desc.Width;
			viewport.Height = (float)tex2d_desc.Height;
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			tex3d = (ID3D11Texture3D*)resource;
			tex3d->GetDesc(&tex3d_desc);
			viewport.Width = (float)tex3d_desc.Width;
			viewport.Height = (float)tex3d_desc.Height;
	}

	state->mOrigContext1->RSSetViewports(1, &viewport);
	state->mContext->mTracker.RecordViewports(1, &viewport);
}


static void ResolveMSAA(ID3D11Resource *dst_resource, ID3D11Resource *src_resource, CommandListState *state)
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

	src = (ID3D11Texture2D*)src_resource;
	dst = (ID3D11Texture2D*)dst_resource;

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

static void SpecialCopyBufferRegion(ID3D11Resource *dst_resource,ID3D11Resource *src_resource,
		CommandListState *state, UINT src_stride, UINT *src_offset,
		UINT buf_src_size, UINT buf_dst_size)
{
	// Copy a byte range from the source buffer into the destination, starting at destination offset 0.
	// This also handles buffer conversions that require a region copy, including constant-buffer size and alignment constraints.
	D3D11_BOX src_box;

	// D3D11_BOX::right is an exclusive end offset, whereas buf_dst_size is a byte count. Calculate the requested end and clamp it to the source buffer's total size so the copy does not extend beyond the source.
	UINT available_size = buf_src_size - *src_offset;
	UINT copy_size = std::min(buf_dst_size, available_size);
	src_box.left = *src_offset;
	src_box.right = *src_offset + copy_size;

	if (src_stride) {
		// The copied byte range must contain whole elements when copying into a structured buffer.
		// Round the end down to the nearest stride boundary.
		src_box.right = (src_box.right - src_box.left) / src_stride * src_stride + src_box.left;
	}

	src_box.top = 0;
	src_box.bottom = 1;
	src_box.front = 0;
	src_box.back = 1;

	state->mOrigContext1->CopySubresourceRegion(dst_resource, 0, 0, 0, 0, src_resource, 0, &src_box);

	// We have effectively removed the offset during the region copy, so set it to 0 to make sure nothing will try to use it again elsewhere:
	*src_offset = 0;
}


#pragma region ResourceCopyOperation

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

bool ViewMatchesResource(ID3D11View *view, ID3D11Resource *resource)
{
	ID3D11Resource *tmp_resource = nullptr;

	view->GetResource(&tmp_resource);
	if (!tmp_resource)
		return false;
	tmp_resource->Release();

	return (tmp_resource == resource);
}

// Returns the equivelent target type of built in targets with pre-existing views, so that we don't go and create a view cache when we already have one we could use directly:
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

// The source's own view, if it is a view of dst_resource of the kind the destination takes. A custom resource holds a view of any kind;
// a pipeline slot needs one of its own kind, which only a QueryInterface can confirm, since the target type a view came from says nothing about what it is.
//
// Widening the target type comparison this replaces to also accept a custom resource on either side would be shorter,
// but SetResource casts a view straight to the destination's type: a shader resource view stored on a resource later bound as cs-u0 would reach CSSetUnorderedAccessViews.
//
// SlotRangeCopyOperation::ViewForSlot applies the same rule to ranges and is not reused here: it is a member of the range operation,
// covers only shader resource and unordered access views, and returns a reference its caller owns,
// where this borrows the source's.
static ID3D11View* UsableRefView(ResourceCopyTarget *dst, CommandListState *state,
		ID3D11View *view, ID3D11Resource *resource)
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
	((IUnknown*)typed)->Release();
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
	CopyResourceToTarget(state, dst, src_info);
}

void ResourceCopyOperation::CopyResourceToTarget(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo src_info)
{
	if (!src_info.resource) {
		COMMAND_LIST_LOG(state, "  Copy source was NULL\n");
		if (!(options & ResourceCopyOptions::UNLESS_NULL)) {
			// Still set destination to null - if we are copying a resource we generally expect it to be there,
			// and this will make errors more obvious if we copy something that doesn't exist. This behaviour can be overridden with the unless_null keyword.
			SetOrDeferResource(state, dst_target, ResourceCopyInfo());
		}
		return;
	}

	ResourceCopyCache cache;
	if (!PrepareDestination(state, dst_target, &src_info, &cache))
		return;

	FillInMissingInfo(src.spec.type, src_info.resource, &src_info);

	if (G->analysis.analyse_frame)
		LogBindFlags(state, dst_target, cache, src_info);

	// What the destination slot ends up bound to.
	// The resource, the view and the size are its own;
	// the rest is taken from the source, once the stage below has refined it:
	ResourceCopyInfo dst_info;
	bool have_destination = true;

	// Region(offset, size) is a byte offset and a byte count.
	// The size is the requested destination copy size,
	// and the copy helper works out the exclusive source end from both:
	if (src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION) {
		src_info.offset = (UINT)src.member_args[0].GetValue(state);
		dst_info.size = (UINT)src.member_args[1].GetValue(state);
	}

	if (options & ResourceCopyOptions::COPY_MASK)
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

	if (!WithinCopyBudget(state, custom_resource))
		return false;

	custom_resource->OverrideOutOfBandInfo(&src_info->format, &src_info->stride);

	// Recorded for ->SourceStride:
	// the stride the data was written with, rather than the destination's own.
	// A custom resource source passes on the stride it recorded in turn,
	// so that a chain of copies still reports the stride it started out with:
	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE) {
		CustomResource* src_custom_resource = src.GetCustomResource(state);
		custom_resource->source_stride = src_custom_resource->source_stride > 0 ? src_custom_resource->source_stride : src_info->stride;
	} else {
		custom_resource->source_stride = src_info->stride;
	}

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
void ResourceCopyOperation::LogBindFlags(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyCache& cache, const ResourceCopyInfo& src_info)
{
	UINT src_bind_flags = get_resource_bind_flags(src_info.resource);
	// Reuse the already resolved custom resource,
	// to avoid evaluating a dynamic pool index twice:
	D3D11_BIND_FLAG dst_bind_flags = cache.custom_resource ? cache.custom_resource->bind_flags : dst_target.BindFlags(state);

	COMMAND_LIST_LOG(state, "  src bind_flags=0x%03x [%S] dst bind_flags=0x%03x [%S]\n",
		src_bind_flags, lookup_enum_bit_names(CustomResourceBindFlagNames, (CustomResourceBindFlags)src_bind_flags).c_str(),
		dst_bind_flags, lookup_enum_bit_names(CustomResourceBindFlagNames, (CustomResourceBindFlags)dst_bind_flags).c_str());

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
		if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource)
			cache.custom_resource->SetHandleInfo(src_info->resource, src_info->offset, dst_info->size);
		// Clears src_info's offset:
		// the region lands at the start of the destination,
		// so nothing downstream may apply it a second time.
		SpecialCopyBufferRegion(dst_info->resource, src_info->resource,
				state, src_info->stride, &src_info->offset,
				src_info->size, dst_info->size);
	} else {
		COMMAND_LIST_LOG(state, "  performing full copy (src_stride=%d src_offset=%d src_size=%d)\n",
			src_info->stride, src_info->offset, src_info->size);
		Profiling::resource_full_copies++;
		if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource)
			cache.custom_resource->SetHandleInfo(src_info->resource, 0, dst_info->size);
		state->mOrigContext1->CopyResource(dst_info->resource, src_info->resource);
	}

	return true;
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

	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID && cache.custom_resource)
		cache.custom_resource->SetHandleInfo(src_info->resource, src_info->offset, dst_info->size ? dst_info->size : src_info->size);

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
		// Not checking for null return as view's are not applicable to all types. Legitimate failures are logged.
		*cache.view = dst_info->view;
	}

	// SetResource supports branching to SetConstantBuffers1 when offset and size are specified.
	// 
	// For `ref` copy to DST ConstantBuffer with `->Region` specified for SRC, we should use SetConstantBuffers1.
	//   `cs-cb0 = ref vs-cb0->Region($offset, $size)`
	// 
	// Here we ensure that SetConstantBuffers1 is never called for non-ref copies to CB.
	if (dst_target.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER
		&& src.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE_REGION
		&& !(options & ResourceCopyOptions::COPY_MASK))
	{
		dst_info->offset = 0;
		dst_info->size = 0;
	}

	SetOrDeferResource(state, dst_target, *dst_info);

	if (options & ResourceCopyOptions::SET_VIEWPORT)
		SetViewportFromResource(state, dst_info->resource);
}

void ResourceCopyOperation::CopyResourceToPool(CommandListState* state, const ResourceCopyInfo& src_info)
{
	CustomResourcePool* custom_resource_pool = dst.custom_resource_pool;

	// Each element is copied to as if it had been named directly,
	// through a local target rather than `dst` rewritten for the duration:
	// `dst` belongs to the command and is shared by every context running it.
	// A bare target is enough:
	// a custom resource destination is only asked for its type and its element,
	// and caches the resource and view on the element itself,
	// so none of the expressions `dst` owns (and cannot copy) apply.
	ResourceCopyTarget element_target;
	element_target.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;

	for (size_t slot_index = 0; slot_index < custom_resource_pool->GetPoolSize(); ++slot_index)
	{
		// Force ring index usage to directly get custom resources from pool slots.
		element_target.SetCustomResource(custom_resource_pool->GetResource((float)slot_index, false, true, true));
		CopyResourceToTarget(state, element_target, src_info);
	}
}

void ResourceCopyOperation::SetOrDeferResource(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& binding)
{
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
		SetOrDeferResource(state, dst, ResourceCopyInfo());
		return;
	}

	ResourceCopyInfo src_info;

	bool named = names_pool_element(src);
	CustomResource *named_element = named ? src.GetCustomResource(state) : nullptr;

	// A named element that resolved to null is a null source, as GetResource would find it:
	// asking it again would evaluate the index a second time.
	if (!named || named_element)
		src_info.resource = src.GetResource(state, &src_info, (options & ResourceCopyOptions::REFERENCE) ? &dst : nullptr, named_element);

	if (pool_source_pending(named_element)) {
		COMMAND_LIST_LOG(state, "  Source is still loading, keeping the destination\n");
		return;
	}

	CopyResolvedSource(state, src_info);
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

	if (src_info.view)
		src_info.view->Release();

	if (src_info.resource)
		src_info.resource->Release();
}

#pragma endregion ResourceCopyOperation
