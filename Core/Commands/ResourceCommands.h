#pragma once

#include "Core/Runtime/ScriptRuntime.h"
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>
#include "Core/Commands/ScriptCommand.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Variables/Variables.h"
#include <memory>
#include <string>

namespace xxmi {

// A callback that receives the running context,
// so a command built once at parse time captures no per-run state.
// A callable taking no arguments is accepted too and ignores the context.
class ContextAction {
public:
	ContextAction() = default;
	ContextAction(std::nullptr_t) {}

	template <typename F,
		std::enable_if_t<std::is_invocable_v<F &, ExecutionContext &>, int> = 0>
	ContextAction(F fn) : fn_(std::move(fn)) {}

	template <typename F,
		std::enable_if_t<!std::is_invocable_v<F &, ExecutionContext &> && std::is_invocable_v<F &>, int> = 0>
	ContextAction(F fn) : fn_([fn = std::move(fn)](ExecutionContext &) mutable { fn(); }) {}

	explicit operator bool() const { return static_cast<bool>(fn_); }
	void operator()(ExecutionContext &context) const { fn_(context); }

private:
	std::function<void(ExecutionContext &)> fn_;
};

}

// Portable filter copy dispatch moved from Graphics/DirectX11/Commands/CommandList.cpp
// (ResourceFilterCopyOperation). The ResourceFilter payload stays backend;
// the dispatch shape is injected.




namespace xxmi {

class ResourceFilterCopyOperation : public ScriptCommand {
public:
	enum class SourceKind { FILTER, EMPTY };
	SourceKind src_kind;

	// Injected filter actions:
	ContextAction copy_filter_fields;   // dst.filter->CopyMetadataFrom(*src.filter)
	ContextAction reset_filter;         // dst.filter->SetSource(nullptr)

	ResourceFilterCopyOperation() :
		src_kind(SourceKind::EMPTY)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLog((ini_line + L"\n").c_str());

		switch (src_kind)
		{
		case SourceKind::FILTER:
			if (copy_filter_fields)
				copy_filter_fields(context);
			return;

		case SourceKind::EMPTY:
			if (reset_filter)
				reset_filter(context);
		}
	}
};

}

// Portable pool copy moved from Graphics/DirectX11/Commands/CommandList.cpp
// (PoolCopyOperation, CopyPoolToPool).
// Pool operations are injected as callbacks because CustomResourcePool is a backend type (F25).




namespace xxmi {

class PoolCopyOperation : public ScriptCommand {
public:
	// Resolved source kind at parse time:
	enum class SourceKind { POOL, EMPTY };
	SourceKind src_kind;

	// Injected pool actions (backend resolves the ResourceCopyTarget):
	ContextAction invalidate_resolved;      // invalidate_resolved_resources(state)
	ContextAction copy_pool_to_pool;        // CopyPoolToPool body (metadata/ref + failed_root)
	ContextAction reset_elements_resource;  // ResetElements(ResetType::Resource)
	ContextAction reset_elements_variable;  // ResetElements(ResetType::Variable)
	ContextAction reset_pool;               // ResetPool(false)

	// Destination evaluation mode for the EMPTY source (POOL_FULL_RANGE_*):
	enum class EmptyDstMode { POOL_FULL_RANGE_RESOURCE, POOL_FULL_RANGE_VARIABLE, RESET_POOL };
	EmptyDstMode empty_dst_mode;

	PoolCopyOperation() :
		src_kind(SourceKind::EMPTY),
		empty_dst_mode(EmptyDstMode::RESET_POOL)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLog((ini_line + L"\n").c_str());

		// Pools change without going through SetResource():
		if (invalidate_resolved)
			invalidate_resolved(context);

		switch (src_kind)
		{
		case SourceKind::POOL:
			if (copy_pool_to_pool)
				copy_pool_to_pool(context);
			return;

		case SourceKind::EMPTY:
			switch (empty_dst_mode)
			{
			case EmptyDstMode::POOL_FULL_RANGE_RESOURCE:
				if (reset_elements_resource)
					reset_elements_resource(context);
				return;

			case EmptyDstMode::POOL_FULL_RANGE_VARIABLE:
				if (reset_elements_variable)
					reset_elements_variable(context);
				return;

			default:
				if (reset_pool)
					reset_pool(context);
			}
		}
	}
};

}

// Pure ring-order math for pool range copies.
// PoolRangeCopyOperation::CopyOrder in Graphics/DirectX11/Commands/PoolCommands.cpp calls it.
// The command itself stays in the backend:
// it drives per-element copies through ResourceCopyOperation.


namespace xxmi::core {

enum class PoolRangeCopyOrder { FORWARD, BACKWARD, NONE, INVALID };

// Within one pool a later element may be the source of an earlier write, or the reverse,
// and indices wrap around the ring, so the distance is taken modulo the pool size.
// ResolveRange() has rejected an empty pool and a range larger than its pool.
// ring_index(src)/ring_index(dst) supply the wrapped indices (PoolIndex::RingIndex);
// warn receives the wrap-onto-itself message (the backend routes it to LogOverlayW).
inline PoolRangeCopyOrder PoolRangeCopyOrderFor(
	const size_t pool_size,
	const size_t dst_first_wrapped,
	const size_t src_first_wrapped,
	const unsigned count,
	void (*warn)(void*) = nullptr,
	void *warn_context = nullptr)
{
	// Ring indices are below size, so the sum cannot wrap the unsigned type:
	const size_t distance = (dst_first_wrapped + pool_size - src_first_wrapped) % pool_size;

	// The range is copied onto itself:
	if (distance == 0)
		return PoolRangeCopyOrder::NONE;

	// The destination starts after the end of the source:
	if (distance >= count)
		return PoolRangeCopyOrder::FORWARD;

	// The destination also overlaps the source from the other side of the ring,
	// so any order reads an element after it was overwritten:
	if (pool_size - distance < count) {
		if (warn)
			warn(warn_context);
		return PoolRangeCopyOrder::INVALID;
	}

	// The destination starts inside the source:
	return PoolRangeCopyOrder::BACKWARD;
}

}

// Portable pool variable assignment moved from Graphics/DirectX11/Commands/CommandList.cpp
// (PoolVariableOperation, SetVariableValue, SetAllPoolVariables).
// The backend resolves the ResourceCopyTarget at parse time,
// and injects a pool-variable accessor.



namespace xxmi {

class PoolVariableOperation : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;

	// Resolved target kind: one variable, an entry of a filter pool, the whole pool, or nothing.
	// NONE is a target the parser accepts but that names no variable ($PoolFoo[$a:$b]):
	// 1.4.6 evaluated the expression and set nothing.
	enum class TargetKind { VARIABLE, FILTER_ENTRY, POOL, NONE };
	TargetKind target_kind = TargetKind::VARIABLE;

	// For VARIABLE: the single variable to set,
	// resolved on each run (dst.GetPoolVariable(state, true)):
	std::function<ScriptVariable*(ExecutionContext &)> resolve_variable;

	// For FILTER_ENTRY: FilterPoolEntries::StoreVariable, which takes the value instead of giving out a variable:
	std::function<void(float)> store_entry;

	// For POOL: iterate all slots. The size is read on each run;
	// get_variable(slot) is CustomResourcePool::GetVariable with use_ring_index=true, is_assignment=true:
	std::function<unsigned()> get_pool_size;
	std::function<ScriptVariable*(unsigned)> get_variable;

	// Injected globals (read at run time):
	std::function<bool()> analyse_frame;
	bool *user_config_dirty = nullptr;

	// Value formatter for the analyse_frame log line (backend log_float):
	std::function<std::wstring(float)> format_value;

	// Injected variable, pool size and analyse flag are called on each run, so one instance is thread-safe:
	void run(ExecutionContext &context) override
	{
		const bool analyse = analyse_frame();

		// The expression runs before the target is resolved, as in 1.4.6:
		// both sides may allocate pool slots for new keys, so the order decides which key evicts which.
		const float value = expression->evaluate(context);

		switch (target_kind)
		{
		case TargetKind::VARIABLE:
			SetVariableValue(context, resolve_variable(context), value, analyse);

			return;
		case TargetKind::FILTER_ENTRY:
			store_entry(value);
			LogAssignment(context, value, analyse);

			return;
		case TargetKind::POOL:
			SetAllPoolVariables(context, value, get_pool_size(), analyse);

			return;
		case TargetKind::NONE:
			return;
		}
	}

private:
	void LogAssignment(ExecutionContext &context, const float value, const bool analyse) const
	{
		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLog((ini_line + L"\n").c_str());

		if (analyse)
			context.ScriptLog((L"  = " + format_value(value) + L"\n").c_str());
	}

	void SetVariableValue(ExecutionContext &context, ScriptVariable *dst, const float value, const bool analyse) const
	{
		const float orig = dst->fval;

		dst->fval = value;
		LogAssignment(context, value, analyse);

		if (dst->flags & VariableFlags::PERSIST && dst->fval != orig && user_config_dirty)
			*user_config_dirty = true;
	}

	void SetAllPoolVariables(ExecutionContext &context, const float value, const unsigned size, const bool analyse) const
	{
		for (unsigned slot_index = 0; slot_index < size; ++slot_index)
			SetVariableValue(context, get_variable(slot_index), value, analyse);
	}
};

}
