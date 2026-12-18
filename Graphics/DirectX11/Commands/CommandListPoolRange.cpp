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
#include <string>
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


#pragma region PoolRangeCopyOperation

bool PoolRangeCopyOperation::optimise(xxmi::d3d11::D3D11Device *device)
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

// "PoolFoo[3]" for the frame analysis log:
static std::wstring pool_element_log_name(const ResourceCopyTarget &target, int pool_first, unsigned index)
{
	return target.custom_resource_pool->name + L"[" + std::to_wstring(pool_first + (int)index) + L"]";
}

void PoolRangeCopyOperation::CopyElement(CommandListState *state, ResourceCopyOperation &element_op, int src_first, int dst_first, unsigned index)
{
	ResourceCopyInfo src_info;
	std::wstring dst_name, src_name;

	if (G->analysis.analyse_frame) {
		dst_name = pool_element_log_name(dst, dst_first, index);
		src_name = pool_element_log_name(src, src_first, index);
	}

	CustomResource *source = pool_element(src.custom_resource_pool, src_first, index, false);
	element_op.src.SetCustomResource(source);
	// Only read for its bind flags, which come from the pool's template:
	// the real destination waits until the source is known to be copied.
	element_op.dst.SetCustomResource(dst.custom_resource_pool->ResolvePool()->resource_template);
	src_info.resource = element_op.src.GetResource(state, &src_info, (options & ResourceCopyOptions::REFERENCE) ? &element_op.dst : nullptr);

	// unless_null must leave the element exactly as it was,
	// so bail before resolving it as an assignment, which postpones its expiration.
	// A source still loading its file is left out the same way:
	bool pending = pool_source_pending(source);
	if (pending || (!src_info.resource && (options & ResourceCopyOptions::UNLESS_NULL))) {
		SLOT_RANGE_LOG(state, "  %S = %s %S: source is %s, keeping current resource\n",
			dst_name.c_str(), copy_type_name(options), src_name.c_str(), pending ? "still loading" : "NULL");
		if (src_info.view)
			src_info.view->Release();
		return;
	}

	SLOT_RANGE_LOG(state, "  %S = %s %S\n", dst_name.c_str(), copy_type_name(options), src_name.c_str());

	element_op.dst.SetCustomResource(pool_element(dst.custom_resource_pool, dst_first, index, true));
	state->extra_indent += 2;
	element_op.CopyResolvedSource(state, src_info);
	state->extra_indent -= 2;
}

// Within one pool a later element may be the source of an earlier write, or the reverse,
// and indices wrap around the ring, so the distance is taken modulo the pool size.
// ResolveRange() has rejected an empty pool and a range larger than its pool.
void PoolRangeCopyOperation::WarnWraps(void *context)
{
	auto *self = static_cast<PoolRangeCopyOperation*>(context);

	LogOverlayW(LOG_WARNING, L"Pool range wraps onto itself, skipping the copy\n - [%ls]\n", self->ini_line.c_str());
}

PoolRangeCopyOperation::Order PoolRangeCopyOperation::CopyOrder(int src_first, int dst_first, unsigned count)
{
	CustomResourcePool *pool = dst.custom_resource_pool->ResolvePool();

	// Different root pools have no element in common, so no order can read an overwritten element:
	if (pool != src.custom_resource_pool->ResolvePool())
		return Order::FORWARD;

	// The ring math and the wrap warning route live in Core (PoolRangeCopy.h):
	xxmi::core::PoolRangeCopyOrder order = xxmi::core::PoolRangeCopyOrderFor(
		pool->GetPoolSize(), pool->RingIndex((float)dst_first), pool->RingIndex((float)src_first),
		count, WarnWraps, this);

	switch (order) {
	case xxmi::core::PoolRangeCopyOrder::FORWARD:
		return Order::FORWARD;
	case xxmi::core::PoolRangeCopyOrder::BACKWARD:
		return Order::BACKWARD;
	case xxmi::core::PoolRangeCopyOrder::NONE:
		return Order::NONE;
	default:
		return Order::INVALID;
	}
}

void PoolRangeCopyOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	int src_first = 0, dst_first = 0;
	unsigned src_count = 0, dst_count = 0;

	if (!src.ResolveRange(state, &src_first, &src_count) || !dst.ResolveRange(state, &dst_first, &dst_count))
		return;

	if (src_count != dst_count) {
		LogOverlayW(LOG_WARNING, L"Pool range sizes differ (%u vs %u)\n - [%ls]\n", dst_count, src_count, ini_line.c_str());
		return;
	}

	// Walk away from the overlap so that no element is read after it was overwritten:
	Order order = CopyOrder(src_first, dst_first, src_count);
	switch (order) {
	case Order::FORWARD:
	case Order::BACKWARD:
		break;
	case Order::NONE:
		COMMAND_LIST_LOG(state, "  range copied onto itself, nothing to do\n");
		return;
	case Order::INVALID:
	default:
		return;
	}

	// The command is shared by contexts, so the op is per thread; reused to avoid a per-draw allocation:
	static thread_local ResourceCopyOperation element_op;
	element_op.options = options;
	element_op.log_line = &ini_line;
	element_op.src.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	element_op.dst.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;

	for (unsigned n = 0; n < src_count; n++)
		CopyElement(state, element_op, src_first, dst_first, order == Order::BACKWARD ? src_count - 1 - n : n);

	element_op.log_line = nullptr;
}

#pragma endregion PoolRangeCopyOperation
