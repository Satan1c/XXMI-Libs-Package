// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/FilterIndexLookup.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


// Whether the fetch of the current slots is needed to keep the ones whose source may still be loading.
// Cheap and free of side effects, so that pools without a file take the old path untouched.
static bool may_keep_pending_slots(const ResourceCopyTarget &src, CustomResource *single_source, int pool_first, unsigned count)
{
	if (!G->resources.async_resource_load || !src.custom_resource_pool)
		return false;

	if (src.spec.type == ResourceCopyTargetType::POOL)
		return src.custom_resource_pool->MayHavePendingFile(pool_first, count);

	return single_source && !single_source->ini_desc.filename.empty() && !single_source->substantiated;
}


#pragma region SlotRangeCopyOperation

// Everything bound to a slot range, in the form the XXGet/XXSet calls take it. A range is either cb slots or t/u slots,
// never both, and there are far fewer cb slots than resource slots, so only one of the two arrays is in use:
struct SlotRangeBindings {
	const bool is_cb;
	ID3D11View *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
	ID3D11Buffer *buffers[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	UINT cb_offsets[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	UINT cb_sizes[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	// Indexed like views, which is the range's index and not the UAV slot:
	UINT uav_counters[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];

	explicit SlotRangeBindings(bool is_cb) : is_cb(is_cb)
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

	// Binds what a deferred single slot operation produced, taking over the reference this range uses and dropping the other:
	void Take(unsigned index, DeferredBinding &binding)
	{
		Release(index);
		if (is_cb) {
			buffers[index] = (ID3D11Buffer*)binding.resource;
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

	// The slot's contents as a copy from it needs them, matching what GetResource() hands a single slot operation.
	// AddRef'd, may be null:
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
	ID3D11View* View(unsigned index) const { return is_cb ? nullptr : views[index]; }
	UINT Offset(unsigned index) const { return is_cb ? cb_offsets[index] : 0; }
	UINT Size(unsigned index) const { return is_cb ? cb_sizes[index] : 0; }
};

// Whole-range pipeline access for the slot types that support ranges.
// Returned views/buffers are AddRef'd like the single slot GetResource().
static void GetSlotRange(CommandListState *state, ResourceCopyTarget &target, unsigned first, unsigned count, SlotRangeBindings &bindings)
{
	D3D11StateTracker &tracker = state->mContext->mTracker;

	switch (target.spec.type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		FlushD3D11ScriptSlots(state);
		GetShaderResourcesBatch(tracker, target.spec.shader_type, first, count, (ID3D11ShaderResourceView**)bindings.views);
		break;
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		GetUnorderedAccessViewsBatch(tracker, target.spec.shader_type, first, count, (ID3D11UnorderedAccessView**)bindings.views);
		break;
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		FlushD3D11ScriptSlots(state);
		GetConstantBuffersBatch(tracker, target.spec.shader_type, first, count, bindings.buffers, bindings.cb_offsets, bindings.cb_sizes);
		// Same unit conversion as GetResource(): constants -> bytes
		for (unsigned i = 0; i < count; i++) {
			bindings.cb_offsets[i] *= 16;
			bindings.cb_sizes[i] *= 16;
		}
		break;
	}
}

static void SetSlotRange(CommandListState *state, ResourceCopyTarget &target, unsigned first, unsigned count, const SlotRangeBindings &bindings)
{
	D3D11StateTracker &tracker = state->mContext->mTracker;

	// An older pending bind must not be made after this one, over what it binds:
	FlushD3D11ScriptSlots(state);

	// As in SetResource(): a resolve describes what was bound before this.
	invalidate_resolved_resources(state);

	UINT cb_first[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
	UINT cb_counts[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
	bool cb_regions = false;

	if (target.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER) {
		// Same split as SetResource(): a region of a buffer needs XXSetConstantBuffers1,
		// and its windows are per slot, so one region sends every slot through it.
		// Without one the plain call stays, since a driver may refuse constant buffer offsetting.
		for (unsigned i = 0; i < count; i++) {
			if (bindings.cb_sizes[i]) {
				// Bytes -> constants of 16 bytes each, as in SetResource():
				cb_first[i] = bindings.cb_offsets[i] / 16;
				cb_counts[i] = bindings.cb_sizes[i] / 16;
				cb_regions = true;
			} else {
				// No region: the widest window there is,
				// which the runtime intersects with the buffer to bind all of it.
				cb_first[i] = 0;
				cb_counts[i] = D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT;
			}
		}
	}

	switch (target.spec.type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		SetShaderResourcesBatch(tracker, target.spec.shader_type, first, count, (ID3D11ShaderResourceView *const *)bindings.views);
		break;
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		SetUnorderedAccessViewsBatch(tracker, target.spec.shader_type, first, count,
				(ID3D11UnorderedAccessView *const *)bindings.views, bindings.uav_counters);
		break;
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		if (cb_regions) {
			SetConstantBufferRegionsBatch(tracker, target.spec.shader_type, first, count, bindings.buffers, cb_first, cb_counts);
			break;
		}
		SetConstantBuffersBatch(tracker, target.spec.shader_type, first, count, bindings.buffers);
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
	for (ResourceCopyTarget *target : { &src, &dst }) {
		if (target->range_start)
			ret = optimise_command_list_expression(*target->range_start) || ret;
		if (target->range_end)
			ret = optimise_command_list_expression(*target->range_end) || ret;
	}
	return ret;
}

// View of the slot's type for resource, AddRef'd. Prefers the source's own view when it is already of that type
// (e.g. the SRV saved from this very slot), otherwise creates one and caches it per slot.
ID3D11View* SlotRangeCopyOperation::ViewForSlot(CommandListState *state, unsigned index, ID3D11Resource *resource, ID3D11View *src_view)
{
	if (src_view && ViewMatchesResource(src_view, resource)) {
		REFIID iid = dst.spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW
			? __uuidof(ID3D11UnorderedAccessView) : __uuidof(ID3D11ShaderResourceView);
		void *typed = nullptr;
		if (SUCCEEDED(src_view->QueryInterface(iid, &typed)))
			return (ID3D11View*)typed;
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

	// Nothing to describe the resource with:
	// a range binds whole elements, and a buffer one would have come with a view of its own above.
	ID3D11View *view = CreateCompatibleView(&dst, resource, state, ResourceCopyInfo(), options);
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
	bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;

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
	static const int plain_ref = (int)ResourceCopyOptions::REFERENCE
		| (int)ResourceCopyOptions::UNLESS_NULL
		| (int)ResourceCopyOptions::NO_VIEW_CACHE;
	return ((int)options & ~plain_ref) && src.spec.type != ResourceCopyTargetType::EMPTY;
}


// "copy" or "ref" for the frame analysis log:
const char* copy_type_name(ResourceCopyOptions options)
{
	return (options & ResourceCopyOptions::COPY_MASK) ? "copy" : "ref";
}


// Runs a regular single slot operation for one slot of the range, and takes the binding it would have made for SetSlotRange to apply with the rest.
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
		return;
	}

	state->extra_indent += 2;
	op->CopyResourceToResource(state, src_info);
	state->extra_indent -= 2;
	op->deferred = nullptr;
	if (src_info.view)
		src_info.view->Release();
	if (src_info.resource)
		src_info.resource->Release();

	// Nothing assigned means unless_null found a null source and the slot keeps whatever it was bound to:
	if (binding.assigned)
		bindings.Take(index, binding);
}

// Binds the source resource itself, through a view of the slot's type where the slot takes one.
void SlotRangeCopyOperation::BindSlotRef(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source)
{
	ID3D11Resource *resource = nullptr;
	ID3D11View *src_view = nullptr;
	UINT uav_counter = xxmi::UAV_COUNT_KEEP;

	if (source) {
		ResourceCopyTarget element;
		element.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
		element.SetCustomResource(source);
		ResourceCopyInfo element_info;
		resource = element.GetResource(state, &element_info, &dst);
		src_view = element_info.view;
		uav_counter = element_info.uav_counter;
	}

	// A source still loading keeps the slot's binding, as unless_null does:
	bool keep_binding = (options & ResourceCopyOptions::UNLESS_NULL)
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
		bindings.buffers[index] = (ID3D11Buffer*)resource; // takes the GetResource() reference
	} else {
		bindings.views[index] = ViewForSlot(state, index, resource, src_view);
		bindings.uav_counters[index] = uav_counter;
		resource->Release();
	}

	if (src_view)
		src_view->Release();
}

void SlotRangeCopyOperation::RunBind(CommandListState *state, unsigned first, unsigned count, int pool_first)
{
	SlotRangeBindings bindings(dst.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER);
	bool use_slot_ops = UsesSlotOps();

	// A single custom resource (ResourceFoo or PoolFoo[$i]) goes to every slot:
	CustomResource *single_source = nullptr;
	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE)
		single_source = src.GetCustomResource(state);

	// Slots kept by unless_null are rebound exactly as fetched, including a cb region the game bound with XXSetConstantBuffers1.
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

// Hands one slot's contents to a regular single slot operation, which is what ResourceCopyOperation::run() does for a slot source.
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

// Stores one slot's contents in the pool element,
// as "PoolFoo[n] = ref <slot>" would.
void SlotRangeCopyOperation::FetchSlotRef(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource)
{
	ResourceCopyTarget target;

	SLOT_RANGE_LOG(state, "  %S = ref %s%s\n", element->name.c_str(), slot_log_name(src, slot).c_str(), resource ? "" : ": source is NULL");

	// Same accounting as a single-slot "ref" copy (CopyResourceToResource):
	if (resource)
		Profiling::resource_reference_copies++;

	target.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	target.SetCustomResource(element);
	ResourceCopyInfo binding(resource, bindings.View(index));
	binding.offset = bindings.Offset(index);
	binding.size = bindings.Size(index);
	target.SetResource(state, binding);
}

void SlotRangeCopyOperation::RunFetch(CommandListState *state, unsigned first, unsigned count, int pool_first)
{
	SlotRangeBindings bindings(src.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER);
	bool use_slot_ops = UsesSlotOps();

	GetSlotRange(state, src, first, count, bindings);

	for (unsigned i = 0; i < count; i++) {
		ID3D11Resource *resource = bindings.Resource(i);

		// unless_null must leave the element exactly as it was, so bail before resolving it: the lookup below is an assignment,
		// which postpones the element's expiration and can lazily create its resource even though nothing is written to it.
		if (!resource && (options & ResourceCopyOptions::UNLESS_NULL)) {
			SLOT_RANGE_LOG(state, "  %S[%d] = %s %s: source is NULL, keeping current resource\n",
				dst.custom_resource_pool->name.c_str(), pool_first + (int)i, copy_type_name(options), slot_log_name(src, first + i).c_str());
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

	bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;
	ResourceCopyTarget &slots = bind ? dst : src;
	ResourceCopyTarget &other = bind ? src : dst;
	bool has_pool = other.spec.type == ResourceCopyTargetType::POOL;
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

	unsigned first = (unsigned)slot_first;

	if (bind)
		RunBind(state, first, count, pool_first);
	else
		RunFetch(state, first, count, pool_first);
}

#pragma endregion SlotRangeCopyOperation
