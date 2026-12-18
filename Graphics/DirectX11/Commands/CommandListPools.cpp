// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "../../../Script/Commands/AssignmentParse.h"
#include "CommandListLog.h"
#include "../../../Core/Commands/IndexedParamOverride.h"
#include "../../../Core/FilterIndexLookup.h"
#include "D3D11Operands.h"
#include "D3D11CommandFactory.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


// A pool element still loading its file is null, which an assignment from it must not copy over the destination.
// Only meaningful after the source was resolved, since that is what starts the read.
bool pool_source_pending(const CustomResource *element)
{
	return element && element->IsFileLoadPending();
}


#pragma region ResourcePool

ResourcePool::~ResourcePool()
{
	ResourcePoolCache::iterator i;

	for (i = cache.begin(); i != cache.end(); i++) {
		if (i->second.first)
			i->second.first->Release();
	}
	cache.clear();
}

void ResourcePool::emplace(uint32_t hash, ID3D11Resource *resource, ID3D11Device *device)
{
	if (resource)
		resource->AddRef();
	cache.emplace(hash, pair<ID3D11Resource*, ID3D11Device*>{resource, device});
}

#pragma endregion ResourcePool


#pragma region DeferredBindFlags

// (src, dst) pairs of custom resources linked by a reference copy during the current config load.
// src must eventually carry every bind flag dst carries.
static std::vector<std::pair<CustomResource*, CustomResource*>> deferred_bind_flags;

void DeferBindFlagsPropagation(CustomResource* src, CustomResource* dst)
{
	if (src && dst && src != dst)
		deferred_bind_flags.emplace_back(src, dst);
}

void ClearDeferredBindFlags()
{
	deferred_bind_flags.clear();
}

void PropagateDeferredBindFlags()
{
	// A chain like "ResourceA = ref ResourceB" + "ps-t0 = ref ResourceA" can be parsed in either order,
	// and the one-hop propagation done while parsing only sees the flags dst has at that moment.
	// Walk the edges until nothing changes so flags flow through the whole chain regardless of parse order.
	bool changed;
	do {
		changed = false;
		for (const auto& edge : deferred_bind_flags) {
			CustomResource* src = edge.first;
			CustomResource* dst = edge.second;

			if (!(dst->bind_flags & ~src->bind_flags) && !(dst->misc_flags & ~src->misc_flags))
				continue;

			D3D11_BIND_FLAG old_bind_flags = src->bind_flags;
			D3D11_RESOURCE_MISC_FLAG old_misc_flags = src->misc_flags;

			// Incompatible flags (e.g. constant_buffer) are warned about by AddFlags and leave src unchanged,
			// so they cannot loop forever.
			src->AddFlags(dst->bind_flags, dst->misc_flags, true);

			if (src->bind_flags != old_bind_flags || src->misc_flags != old_misc_flags)
				changed = true;
		}
	} while (changed);

	deferred_bind_flags.clear();
}

#pragma endregion DeferredBindFlags


#pragma region PoolCopyOperation

// What the portable pool copy acts on, shared by the actions injected into it:
struct PoolCopyTargets {
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options;
	CustomResourcePool* failed_root = nullptr;
};

static void copy_pool_to_pool(PoolCopyTargets& targets, CommandListState* state)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (targets.failed_root) {
		if (targets.src.custom_resource_pool && targets.failed_root != targets.src.custom_resource_pool->ResolvePool())
			targets.failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	if (targets.options & ResourceCopyOptions::COPY_MASK)
	{
		if (targets.options & ResourceCopyOptions::COPY_DESC) {
			COMMAND_LIST_LOG(state, "  copying pool metadata\n");
			targets.dst.custom_resource_pool->CopyMetadataFrom(*targets.src.custom_resource_pool);
		}
	}
	else {
		COMMAND_LIST_LOG(state, "  copying pool by reference\n");
		if (!targets.dst.custom_resource_pool->SetSourcePool(targets.src.custom_resource_pool)) {
			// Cyclic reference encountered. Enter "failed" state.
			targets.failed_root = targets.src.custom_resource_pool->ResolvePool();
		}
	}
}

// The dispatch shape is portable (Core PoolCopyOperation.h):
// it flushes the pending binds, logs the ini_line, invalidates the resolved resources,
// then dispatches on the source kind. The bodies are the original ones:
static void wire_pool_copy_operation(xxmi::PoolCopyOperation& portable, const std::shared_ptr<PoolCopyTargets>& targets)
{
	portable.enter_command = flush_pending_binds_action;
	portable.invalidate_resolved = [](xxmi::ExecutionContext &context) {
		invalidate_resolved_resources(&as_d3d11_state(context));
	};
	portable.copy_pool_to_pool = [targets](xxmi::ExecutionContext &context) {
		copy_pool_to_pool(*targets, &as_d3d11_state(context));
	};

	if (targets->src.spec.type == ResourceCopyTargetType::POOL) {
		portable.src_kind = xxmi::PoolCopyOperation::SourceKind::POOL;
		return;
	}

	portable.src_kind = xxmi::PoolCopyOperation::SourceKind::EMPTY;
	switch (targets->dst.spec.evaluation_mode)
	{
	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE:
		// Set all pool resourcers to null.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_RESOURCE;
		portable.reset_elements_resource = [targets]() {
			targets->dst.custom_resource_pool->ResetElements(PoolElement::ResetType::Resource);
		};
		break;

	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE:
		// Set all pool variables to `pool_variable_default_value`.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_VARIABLE;
		portable.reset_elements_variable = [targets]() {
			targets->dst.custom_resource_pool->ResetElements(PoolElement::ResetType::Variable);
		};
		break;

	default:
		// Reset pool index metadata and proxy state.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::RESET_POOL;
		portable.reset_pool = [targets]() {
			targets->dst.custom_resource_pool->ResetPool(false);
		};
		break;
	}
}

// Defined here, next to the actions it wires, which are local to this file.
std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreatePoolCopy(xxmi::PoolCopySpec &&spec)
{
	auto targets = std::make_shared<PoolCopyTargets>();
	targets->src.Adopt(std::move(spec.src));
	targets->dst.Adopt(std::move(spec.dst));
	targets->options = spec.options;

	auto operation = std::make_unique<xxmi::PoolCopyOperation>();
	wire_pool_copy_operation(*operation, targets);

	return operation;
}

#pragma endregion PoolCopyOperation


#pragma region PoolVariableOperation

// The variable-write shape is portable (Core PoolVariableOperation.h):
// it flushes the pending binds, resolves the target and the pool size on each run,
// then evaluates the expression. The target kind is fixed by the parsed dst:
static void wire_pool_variable_operation(xxmi::PoolVariableOperation& portable, const std::shared_ptr<PoolVariableTarget>& target)
{
	portable.enter_command = flush_pending_binds_action;
	portable.analyse_frame = []() { return G->analysis.analyse_frame; };
	portable.user_config_dirty = &G->config.user_config_dirty;
	portable.format_value = xxmi::FormatLogFloat;

	if (target->dst.spec.type == ResourceCopyTargetType::POOL) {
		portable.target_kind = xxmi::PoolVariableOperation::TargetKind::POOL;
		portable.get_pool_size = [target]() {
			return (unsigned)target->dst.custom_resource_pool->GetPoolSize();
		};
		portable.get_variable = [target](unsigned slot_index) {
			return target->dst.custom_resource_pool->GetVariable((float)slot_index, false, true, true);
		};
		return;
	}

	portable.target_kind = xxmi::PoolVariableOperation::TargetKind::VARIABLE;
	portable.resolve_variable = [target](xxmi::ExecutionContext &context) {
		return target->dst.GetPoolVariable(&as_d3d11_state(context), true);
	};
}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreatePoolVariableOperation(xxmi::PoolVariableSpec &&spec)
{
	auto target = std::make_shared<PoolVariableTarget>();
	target->dst.Adopt(std::move(spec.dst));

	auto operation = std::make_unique<::PoolVariableOperation>();
	operation->expression = std::move(spec.expression);
	operation->target = target;
	wire_pool_variable_operation(*operation, target);

	return operation;
}

#pragma endregion PoolVariableOperation


// The pool element paired with the slot at `index` in the range. Range bounds are element indices on every pool type,
// so this bypasses the fifo / spatial key lookup (use_ring_index):
CustomResource* pool_element(CustomResourcePool *pool, int pool_first, unsigned index, bool is_assignment)
{
	// GetResource(id, template_lookup, use_ring_index, is_assignment):
	return pool->GetResource((float)(pool_first + (int)index), false, true, is_assignment);
}

// "ps-t3" for the frame analysis log:
std::string slot_log_name(const ResourceCopyTarget &target, unsigned slot)
{
	const char *kind = target.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER ? "cb"
		: target.spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW ? "u" : "t";
	char buf[16];
	_snprintf_s(buf, sizeof(buf), _TRUNCATE, "%cs-%s%u", (char)target.spec.shader_type, kind, slot);
	return buf;
}
