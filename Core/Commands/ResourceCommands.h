#pragma once

#include "Core/Runtime/ScriptRuntime.h"
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>
#include "Core/Commands/ScriptCommand.h"
#include <cmath>
#include <string>
#include "Core/Expressions/Expressions.h"
#include "Core/Variables/Variables.h"
#include <memory>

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
	ContextAction enter_command;        // EnterD3D11Command(context, false): flush the pending binds
	ContextAction copy_filter_fields;   // dst.filter->CopyMetadataFrom(*src.filter)
	ContextAction reset_filter;         // dst.filter->SetSource(nullptr)

	ResourceFilterCopyOperation() :
		src_kind(SourceKind::EMPTY)
	{}

	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLogLine(ini_line);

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
	ContextAction enter_command;            // EnterD3D11Command(context, false): flush the pending binds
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
		if (enter_command)
			enter_command(context);

		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLogLine(ini_line);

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

// Pure bounds, size and ring-order math for range copies.
// PoolRangeCopyOperation::CopyOrder in Graphics/DirectX11/Commands/PoolCommands.cpp and PoolVariableOperation call it.
// The resource command itself stays in the backend:
// it drives per-element copies through ResourceCopyOperation.


namespace xxmi::core {

// Past this magnitude a float no longer holds every integer, and a cast to int is undefined for NaN, infinity and huge values.
inline constexpr float MAX_RANGE_INDEX = 16777216.0f;

// Inclusive bounds of a slot range (start and end inside [0, limit)) or of a pool range.
// Pool indices wrap like PoolFoo[-1], so only the size is bounded:
// it is checked on the truncated indices that count is taken from, as [0.9:4.5] spans less than 4 as floats, yet 5 elements as indices.
inline bool ResolveRangeBounds(const float start, const float end, const unsigned limit, const bool wraps,
	int *first, unsigned *count)
{
	if (!(std::fabs(start) <= MAX_RANGE_INDEX && std::fabs(end) <= MAX_RANGE_INDEX))
		return false;

	const bool valid = wraps
		? end >= start && static_cast<float>(static_cast<int>(end) - static_cast<int>(start)) < static_cast<float>(limit)
		: start >= 0 && end >= start && end < static_cast<float>(limit);

	if (!valid)
		return false;

	*first = static_cast<int>(start);
	*count = static_cast<unsigned>(static_cast<int>(end) - static_cast<int>(start) + 1);
	return true;
}

// Resolves the source bounds, then the destination bounds, then compares the sizes, stopping at the first failure.
// The resolvers warn about their own bounds, warn_sizes about a mismatch.
template<typename ResolveSrc, typename ResolveDst, typename WarnSizes>
bool ResolveEqualRanges(ResolveSrc &&resolve_src, ResolveDst &&resolve_dst, WarnSizes &&warn_sizes,
	int *src_first, int *dst_first, unsigned *count)
{
	unsigned src_count = 0, dst_count = 0;

	if (!resolve_src(src_first, &src_count) || !resolve_dst(dst_first, &dst_count))
		return false;

	if (src_count != dst_count) {
		warn_sizes(dst_count, src_count);
		return false;
	}

	*count = src_count;
	return true;
}

inline std::wstring PoolRangeSizesDifferText(const unsigned dst_count, const unsigned src_count, const std::wstring &ini_line)
{
	return L"Pool range sizes differ (" + std::to_wstring(dst_count) + L" vs " + std::to_wstring(src_count)
		+ L")\n - [" + ini_line + L"]\n";
}

inline std::wstring PoolRangeWrapsText(const std::wstring &ini_line)
{
	return L"Pool range wraps onto itself, skipping the copy\n - [" + ini_line + L"]\n";
}

// Where the starts of two ranges sit in the ring of the one pool they resolve to.
struct PoolRingPositions {
	size_t pool_size;
	size_t dst_first_wrapped;
	size_t src_first_wrapped;
};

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

// ring is null when the two ranges resolve to different pools:
inline PoolRangeCopyOrder PoolRangeCopyOrderIn(
	const PoolRingPositions *ring,
	const unsigned count,
	void (*warn)(void*) = nullptr,
	void *warn_context = nullptr)
{
	// Different root pools have no element in common, so no order can read an overwritten element:
	if (!ring)
		return PoolRangeCopyOrder::FORWARD;

	return PoolRangeCopyOrderFor(ring->pool_size, ring->dst_first_wrapped, ring->src_first_wrapped, count, warn, warn_context);
}

}

// Portable pool variable assignment moved from Graphics/DirectX11/Commands/CommandList.cpp
// (PoolVariableOperation, SetVariableValue, SetAllPoolVariables).
// The backend resolves the ResourceCopyTarget at parse time,
// and injects a pool-variable accessor.



namespace xxmi {

// A range of pool variables, resolved on each run.
// element(first, index) is the physical slot first + index,
// so no key is looked up, evicted or copied; the destination one also refreshes the element's expiration.
struct PoolVariableRange {
	std::function<bool(ExecutionContext &, int *, unsigned *)> resolve;
	std::function<ScriptVariable*(int, unsigned)> element;
};

class PoolVariableOperation : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;

	// The pool's declared default, stored by "$PoolFoo[$i] = null", which has no expression:
	std::function<float()> default_value;

	// Resolved target kind: one variable, an entry of a filter pool, the whole pool, a range of it, or nothing.
	// RANGE_COPY copies src_range to dst_range and has no expression.
	// NONE is a target the parser accepts but that names no variable:
	// 1.4.6 evaluated the expression and set nothing.
	enum class TargetKind { VARIABLE, FILTER_ENTRY, POOL, RANGE, RANGE_COPY, NONE };
	TargetKind target_kind = TargetKind::VARIABLE;

	ContextAction enter_command;  // EnterD3D11Command(context, false): flush the pending binds

	// For VARIABLE: the single variable to set,
	// resolved on each run (dst.GetPoolVariable(state, true)):
	std::function<ScriptVariable*(ExecutionContext &)> resolve_variable;

	// Set for a compound assignment to a dynamic index, where expression is only the right hand side:
	// the index is evaluated once, and variable_at finds the variable by it for the read and for the write.
	std::shared_ptr<OperatorNode> compound_operator;
	std::function<float(ExecutionContext &)> evaluate_index;
	std::function<ScriptVariable*(float index, bool is_assignment)> variable_at;

	// For FILTER_ENTRY: FilterPoolEntries::StoreVariable, which takes the value instead of giving out a variable:
	std::function<void(float)> store_entry;

	// For POOL: iterate all slots. The size is read on each run;
	// get_variable(slot) is CustomResourcePool::GetVariable with use_ring_index=true, is_assignment=true:
	std::function<unsigned()> get_pool_size;
	std::function<ScriptVariable*(unsigned)> get_variable;

	// For RANGE and RANGE_COPY: the destination range, and for RANGE_COPY the source range.
	// locate_ring is false for two different pools, which have no element in common:
	PoolVariableRange dst_range;
	PoolVariableRange src_range;
	std::function<bool(int src_first, int dst_first, core::PoolRingPositions *)> locate_ring;
	std::function<void(const std::wstring &)> warn;

	// Injected globals (read at run time):
	std::function<bool()> analyse_frame;
	bool *user_config_dirty = nullptr;

	// Value formatter for the analyse_frame log line (backend log_float):
	std::function<std::wstring(float)> format_value;

	// Injected variable, pool size and analyse flag are called on each run, so one instance is thread-safe:
	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		const bool analyse = analyse_frame();

		if (target_kind == TargetKind::RANGE_COPY) {
			CopyRange(context, analyse);

			return;
		}

		if (compound_operator) {
			ApplyCompoundOperator(context, analyse);

			return;
		}

		// The expression runs before the target is resolved, as in 1.4.6:
		// both sides may allocate pool slots for new keys, so the order decides which key evicts which.
		const float value = expression ? expression->evaluate(context) : default_value();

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
		case TargetKind::RANGE:
			SetRangeVariables(context, value, analyse);

			return;
		case TargetKind::RANGE_COPY:
		case TargetKind::NONE:
			return;
		}
	}

private:
	void LogAssignment(ExecutionContext &context, const float value, const bool analyse) const
	{
		// The original logged "%S\n" (CommandList.cpp):
		context.ScriptLogLine(ini_line);

		if (analyse && context.ScriptLogEnabled())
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

	// The index and the right hand side run before the target is read:
	// both may allocate pool slots for new keys, so the order decides which key evicts which.
	void ApplyCompoundOperator(ExecutionContext &context, const bool analyse) const
	{
		const float index = evaluate_index(context);
		const float operand = expression->evaluate(context);
		const float current = variable_at(index, false)->fval;

		SetVariableValue(context, variable_at(index, true), compound_operator->combine(current, operand), analyse);
	}

	void SetAllPoolVariables(ExecutionContext &context, const float value, const unsigned size, const bool analyse) const
	{
		for (unsigned slot_index = 0; slot_index < size; ++slot_index)
			SetVariableValue(context, get_variable(slot_index), value, analyse);
	}

	void SetRangeVariables(ExecutionContext &context, const float value, const bool analyse) const
	{
		int first = 0;
		unsigned count = 0;

		if (!dst_range.resolve(context, &first, &count))
			return;

		for (unsigned index = 0; index < count; ++index)
			SetVariableValue(context, dst_range.element(first, index), value, analyse);
	}

	static void WarnWraps(void *self)
	{
		const auto *operation = static_cast<PoolVariableOperation *>(self);

		operation->warn(core::PoolRangeWrapsText(operation->ini_line));
	}

	core::PoolRangeCopyOrder CopyOrder(const int src_first, const int dst_first, const unsigned count)
	{
		core::PoolRingPositions ring;
		const bool same_pool = locate_ring(src_first, dst_first, &ring);

		return core::PoolRangeCopyOrderIn(same_pool ? &ring : nullptr, count, WarnWraps, this);
	}

	void CopyRange(ExecutionContext &context, const bool analyse)
	{
		int src_first = 0, dst_first = 0;
		unsigned count = 0;

		const bool resolved = core::ResolveEqualRanges(
			[&](int *first, unsigned *size) { return src_range.resolve(context, first, size); },
			[&](int *first, unsigned *size) { return dst_range.resolve(context, first, size); },
			[&](const unsigned dst_count, const unsigned src_count) {
				warn(core::PoolRangeSizesDifferText(dst_count, src_count, ini_line));
			},
			&src_first, &dst_first, &count);

		if (!resolved)
			return;

		// Walk away from the overlap so that no element is read after it was overwritten.
		// A range copied onto itself has nothing to copy, and one that wraps onto itself was warned about:
		const core::PoolRangeCopyOrder order = CopyOrder(src_first, dst_first, count);
		if (order != core::PoolRangeCopyOrder::FORWARD && order != core::PoolRangeCopyOrder::BACKWARD)
			return;

		for (unsigned step = 0; step < count; ++step) {
			const unsigned index = order == core::PoolRangeCopyOrder::BACKWARD ? count - 1 - step : step;
			const float value = src_range.element(src_first, index)->fval;

			SetVariableValue(context, dst_range.element(dst_first, index), value, analyse);
		}
	}
};

// `param[$a:$b] = $PoolFoo[$c:$d]`: each ini param takes the value of the pool element at the same position.
class IniParamRangeCopy : public ScriptCommand {
public:
	IndexedIniParam target;
	PoolVariableRange source;

	ContextAction enter_command;  // EnterD3D11Command(context, false): flush the pending binds
	std::function<void(const std::wstring &)> warn;
	std::function<bool()> analyse_frame;
	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		context.ScriptLogLine(ini_line);

		int source_first = 0, target_first = 0;
		unsigned count = 0;
		if (!ResolveRanges(context, &source_first, &target_first, &count))
			return;

		const bool log_values = analyse_frame() && context.ScriptLogEnabled();

		for (unsigned index = 0; index < count; ++index) {
			const float value = source.element(source_first, index)->fval;
			float &dest = target.At(target_first + static_cast<int>(index));

			context.update_params |= dest != value;
			dest = value;

			if (log_values)
				context.ScriptLog((L"  ini param override = " + format_value(value) + L"\n").c_str());
		}
	}

private:
	bool ResolveSource(ExecutionContext &context, int *first, unsigned *count) const
	{
		const unsigned invalid_reads = context.invalid_ini_param_reads;

		// As in EvaluateIniParamAssignment, a failed ini param read in a bound drops the write.
		return source.resolve(context, first, count) && invalid_reads == context.invalid_ini_param_reads;
	}

	bool ResolveTarget(ExecutionContext &context, int *first, unsigned *count)
	{
		int last = 0;
		if (!target.Resolve(&context, first, &last))
			return false;

		*count = static_cast<unsigned>(last - *first + 1);
		return true;
	}

	bool ResolveRanges(ExecutionContext &context, int *source_first, int *target_first, unsigned *count)
	{
		return core::ResolveEqualRanges(
			[&](int *first, unsigned *size) { return ResolveSource(context, first, size); },
			[&](int *first, unsigned *size) { return ResolveTarget(context, first, size); },
			[&](const unsigned target_count, const unsigned source_count) {
				warn(core::PoolRangeSizesDifferText(target_count, source_count, ini_line));
			},
			source_first, target_first, count);
	}
};

}
