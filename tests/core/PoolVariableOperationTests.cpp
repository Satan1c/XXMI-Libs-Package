#include "Core/Commands/ResourceCommands.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/Variables/Variables.h"

#include <cassert>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	void ScriptLog(const wchar_t *) override {}
};

class ConstExpr : public Expression {
public:
	float value;
	explicit ConstExpr(const float value) : value(value) {}
	float evaluate(ExecutionContext &) override { return value; }
};

// Two-slot pool that gives a new key the next slot in ring order,
// as a fifo pool does, so the first key looked up gets the first slot.
class FifoPool {
public:
	ScriptVariable slots[2] = {
		ScriptVariable(L"F0", 0.0f, VariableFlags::NONE),
		ScriptVariable(L"F1", 0.0f, VariableFlags::NONE),
	};
	std::vector<int> keys;

	ScriptVariable *lookup(const int key)
	{
		for (size_t slot = 0; slot < keys.size(); ++slot) {
			if (keys[slot] == key)
				return &slots[slot];
		}
		keys.push_back(key);
		return &slots[keys.size() - 1];
	}
};

// Reads its own key from the pool, like `$\pool\[$b]` on the right of an assignment:
class PoolReadExpr : public Expression {
public:
	FifoPool &pool;
	int key;
	PoolReadExpr(FifoPool &pool, const int key) : pool(pool), key(key) {}
	float evaluate(ExecutionContext &) override { return pool.lookup(key)->fval + 1.0f; }
};

// `$\pool\[$a] = $\pool\[$b] + 1` with both keys new: 1.4.6 evaluated the right side first,
// so `b` gets the first slot and `a` the second.
void test_new_keys_on_both_sides_allocate_in_1_4_6_order()
{
	LogContext ctx;
	FifoPool pool;
	constexpr int key_a = 10;
	constexpr int key_b = 20;

	PoolVariableOperation op;
	op.expression = std::make_unique<PoolReadExpr>(pool, key_b);
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.resolve_variable = [&](ExecutionContext &) { return pool.lookup(key_a); };
	op.analyse_frame = [] { return false; };
	op.run(ctx);

	assert(pool.keys.size() == 2);
	assert(pool.keys[0] == key_b);
	assert(pool.keys[1] == key_a);
	assert(pool.slots[1].fval == 1.0f);
}

// `$\pool\[$a] += $\pool\[$b] + 1` where the index is another key each time it is evaluated:
// the key that was read is also the one written to, after the right hand side allocated its own.
void test_compound_assignment_evaluates_the_index_once()
{
	LogContext ctx;
	FifoPool pool;
	constexpr int key_a = 10;
	constexpr int key_b = 20;
	int next_index = key_a;
	std::vector<bool> lookups;
	pool.lookup(key_a)->fval = 5.0f;

	PoolVariableOperation op;
	op.expression = std::make_unique<PoolReadExpr>(pool, key_b);
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.compound_operator = std::make_shared<OperatorNode>([](const float lhs, const float rhs) { return lhs - rhs; }, false, nullptr, nullptr);
	op.evaluate_index = [&](ExecutionContext &) { return static_cast<float>(next_index++); };
	op.variable_at = [&](const float index, const bool is_assignment) {
		assert(pool.keys.back() == key_b);
		lookups.push_back(is_assignment);
		return pool.lookup(static_cast<int>(index));
	};
	op.analyse_frame = [] { return false; };
	op.run(ctx);

	assert(next_index == key_a + 1);
	assert(lookups == (std::vector<bool>{false, true}));
	assert(pool.keys == (std::vector<int>{key_a, key_b}));
	assert(pool.slots[0].fval == 4.0f);
	assert(pool.slots[1].fval == 0.0f);
}

class CountingExpr : public Expression {
public:
	int evaluations = 0;
	float evaluate(ExecutionContext &) override
	{
		++evaluations;
		return 1.0f;
	}
};

class CountingLogContext : public ExecutionContext {
public:
	int logs = 0;
	void ScriptLog(const wchar_t *) override { ++logs; }
};

// `$\pool\[$a:$b] = 1` has no variable to set: the expression runs and nothing else does,
// with no resolver or pool accessor to call.
void test_none_target_evaluates_and_sets_nothing()
{
	CountingLogContext ctx;
	auto expression = std::make_unique<CountingExpr>();
	const CountingExpr &counter = *expression;

	PoolVariableOperation op;
	op.expression = std::move(expression);
	op.target_kind = PoolVariableOperation::TargetKind::NONE;
	op.analyse_frame = [] { return true; };
	op.run(ctx);

	assert(counter.evaluations == 1);
	assert(ctx.logs == 0);
}

// Ring of variables, the shape of a pool for range operations:
// key-addressed access is not offered, only the physical slot.
struct RingPool {
	std::vector<ScriptVariable> slots;
	// Slots read as a source and slots written to, by physical index:
	std::vector<int> reads;
	std::vector<int> writes;

	explicit RingPool(const std::vector<float> &values)
	{
		for (const float value : values)
			slots.emplace_back(L"V", value, VariableFlags::NONE);
	}

	size_t wrap(const int index) const
	{
		const int size = static_cast<int>(slots.size());
		return static_cast<size_t>(((index % size) + size) % size);
	}

	std::vector<float> values() const
	{
		std::vector<float> out;
		for (const auto &slot : slots)
			out.push_back(slot.fval);
		return out;
	}

	PoolVariableRange range(const float start, const float end, const bool is_assignment, int *resolved = nullptr)
	{
		PoolVariableRange range;

		range.resolve = [this, start, end, resolved](ExecutionContext &, int *first, unsigned *count) {
			if (resolved)
				++*resolved;
			return core::ResolveRangeBounds(start, end, static_cast<unsigned>(slots.size()), true, first, count);
		};
		range.element = [this, is_assignment](const int first, const unsigned index) {
			const size_t slot = wrap(first + static_cast<int>(index));
			(is_assignment ? writes : reads).push_back(static_cast<int>(slot));
			return &slots[slot];
		};

		return range;
	}
};

struct RangeCopy {
	PoolVariableOperation op;
	std::vector<std::wstring> warnings;

	RangeCopy(RingPool &dst, const float dst_start, const float dst_end, RingPool &src, const float src_start, const float src_end)
	{
		op.target_kind = PoolVariableOperation::TargetKind::RANGE_COPY;
		op.dst_range = dst.range(dst_start, dst_end, true);
		op.src_range = src.range(src_start, src_end, false);
		op.analyse_frame = [] { return false; };
		op.warn = [this](const std::wstring &text) { warnings.push_back(text); };
		op.locate_ring = [&dst, &src](const int src_first, const int dst_first, core::PoolRingPositions *ring) {
			if (&dst != &src)
				return false;
			ring->pool_size = dst.slots.size();
			ring->dst_first_wrapped = dst.wrap(dst_first);
			ring->src_first_wrapped = dst.wrap(src_first);
			return true;
		};
	}

	void run()
	{
		LogContext ctx;
		op.run(ctx);
	}
};

using Values = std::vector<float>;

void test_range_fill_evaluates_once_before_the_target()
{
	CountingLogContext ctx;
	RingPool pool({0, 0, 0, 0});
	int resolved = 0;
	int evaluations_at_resolve = -1;
	auto expression = std::make_unique<CountingExpr>();
	CountingExpr &counter = *expression;

	PoolVariableOperation op;
	op.expression = std::move(expression);
	op.target_kind = PoolVariableOperation::TargetKind::RANGE;
	op.dst_range = pool.range(1, 3, true, &resolved);
	auto resolve = op.dst_range.resolve;
	op.dst_range.resolve = [&](ExecutionContext &context, int *first, unsigned *count) {
		evaluations_at_resolve = counter.evaluations;
		return resolve(context, first, count);
	};
	op.analyse_frame = [] { return false; };
	op.run(ctx);

	assert(counter.evaluations == 1);
	assert(evaluations_at_resolve == 1);
	assert(resolved == 1);
	assert(pool.values() == (Values{0, 1, 1, 1}));
	assert(pool.reads.empty());
}

void test_range_fill_with_a_bad_range_sets_nothing_but_still_evaluates()
{
	CountingLogContext ctx;
	RingPool pool({5, 5});
	auto expression = std::make_unique<CountingExpr>();
	const CountingExpr &counter = *expression;

	PoolVariableOperation op;
	op.expression = std::move(expression);
	op.target_kind = PoolVariableOperation::TargetKind::RANGE;
	op.dst_range = pool.range(1, 0, true);
	op.analyse_frame = [] { return false; };
	op.run(ctx);

	assert(counter.evaluations == 1);
	assert(pool.values() == (Values{5, 5}));
}

void test_range_copy_equal_size()
{
	RingPool src({1, 2, 3, 4});
	RingPool dst({0, 0, 0, 0});
	RangeCopy copy(dst, 1, 2, src, 2, 3);
	copy.run();

	assert(dst.values() == (Values{0, 3, 4, 0}));
	assert(src.values() == (Values{1, 2, 3, 4}));
	assert(copy.warnings.empty());
	// Only destination elements are requested for assignment, which refreshes their expiration:
	assert(dst.writes == (std::vector<int>{1, 2}));
	assert(dst.reads.empty());
	assert(src.reads == (std::vector<int>{2, 3}));
	assert(src.writes.empty());
}

void test_range_copy_one_element_and_whole_pool()
{
	RingPool src({1, 2, 3});
	RingPool dst({0, 0, 0});

	RangeCopy one(dst, 2, 2, src, 0, 0);
	one.run();
	assert(dst.values() == (Values{0, 0, 1}));

	RangeCopy whole(dst, 0, 2, src, 0, 2);
	whole.run();
	assert(dst.values() == (Values{1, 2, 3}));
	assert(whole.warnings.empty());
}

void test_range_copy_size_mismatch_warns_and_copies_nothing()
{
	RingPool src({1, 2, 3, 4});
	RingPool dst({0, 0, 0, 0});
	RangeCopy copy(dst, 0, 2, src, 0, 0);
	copy.op.ini_line = L"line";
	copy.run();

	assert(dst.values() == (Values{0, 0, 0, 0}));
	assert(copy.warnings == (std::vector<std::wstring>{L"Pool range sizes differ (3 vs 1)\n - [line]\n"}));
}

void test_range_copy_bad_bounds_copy_nothing()
{
	RingPool src({1, 2, 3, 4});
	RingPool dst({0, 0, 0, 0});

	// start > end, on either side, and out of range:
	RangeCopy bad_src(dst, 0, 1, src, 3, 2);
	bad_src.run();
	RangeCopy bad_dst(dst, 2, 1, src, 0, 1);
	bad_dst.run();
	RangeCopy too_big(dst, 0, 4, src, 0, 4);
	too_big.run();

	assert(dst.values() == (Values{0, 0, 0, 0}));
	assert(dst.writes.empty());
}

void test_range_copy_overlap_forward_and_backward()
{
	// Destination ahead of the source: walking forward would read overwritten values.
	RingPool ahead({1, 2, 3, 4, 5, 6});
	RangeCopy shift_up(ahead, 1, 4, ahead, 0, 3);
	shift_up.run();
	assert(ahead.values() == (Values{1, 1, 2, 3, 4, 6}));
	assert(shift_up.warnings.empty());

	RingPool behind({1, 2, 3, 4, 5, 6});
	RangeCopy shift_down(behind, 0, 3, behind, 1, 4);
	shift_down.run();
	assert(behind.values() == (Values{2, 3, 4, 5, 5, 6}));
}

void test_range_copy_onto_itself_does_nothing()
{
	RingPool pool({1, 2, 3, 4});
	RangeCopy copy(pool, 1, 2, pool, 1, 2);
	copy.run();

	assert(pool.values() == (Values{1, 2, 3, 4}));
	assert(pool.writes.empty());
	assert(copy.warnings.empty());
}

void test_range_copy_wrapping_onto_itself_warns_and_copies_nothing()
{
	RingPool pool({1, 2, 3, 4});
	RangeCopy copy(pool, 2, 4, pool, 0, 2);
	copy.op.ini_line = L"line";
	copy.run();

	assert(pool.values() == (Values{1, 2, 3, 4}));
	assert(copy.warnings == (std::vector<std::wstring>{L"Pool range wraps onto itself, skipping the copy\n - [line]\n"}));
}

void test_range_copy_wraps_negative_and_past_the_end_indices()
{
	RingPool src({1, 2, 3, 4});
	RingPool dst({0, 0, 0, 0});
	RangeCopy copy(dst, -1, 0, src, 3, 4);
	copy.run();

	assert(dst.values() == (Values{1, 0, 0, 4}));
}

// The key of a fifo or spatial pool is not part of the slot, so a copy moves values only:
void test_range_copy_leaves_keys_alone()
{
	FifoPool pool;
	pool.lookup(10);
	pool.lookup(20);
	pool.slots[0].fval = 3.0f;
	pool.slots[1].fval = 4.0f;
	const std::vector<int> keys = pool.keys;

	PoolVariableRange range;
	range.resolve = [](ExecutionContext &, int *first, unsigned *count) {
		*first = 0;
		*count = 1;
		return true;
	};
	PoolVariableRange other = range;
	range.element = [&](const int, const unsigned) { return &pool.slots[0]; };
	other.element = [&](const int, const unsigned) { return &pool.slots[1]; };

	PoolVariableOperation op;
	op.target_kind = PoolVariableOperation::TargetKind::RANGE_COPY;
	op.dst_range = range;
	op.src_range = other;
	op.locate_ring = [](int, int, core::PoolRingPositions *) { return false; };
	op.analyse_frame = [] { return false; };
	LogContext ctx;
	op.run(ctx);

	assert(pool.slots[0].fval == 4.0f);
	assert(pool.keys == keys);
	assert(pool.keys.size() == 2);
}

// An entry of a filter pool takes the value, and logs the line and the value like any other variable.
void test_filter_entry_target_stores_the_value()
{
	CountingLogContext ctx;
	float stored = 0.0f;

	PoolVariableOperation op;
	op.expression = std::make_unique<ConstExpr>(7.5f);
	op.target_kind = PoolVariableOperation::TargetKind::FILTER_ENTRY;
	op.store_entry = [&](const float value) { stored = value; };
	op.analyse_frame = [] { return true; };
	op.format_value = [](const float value) { return std::to_wstring(value); };
	op.run(ctx);

	assert(stored == 7.5f);
	assert(ctx.logs == 2);
}

// "= null" has no expression and stores the pool's declared default, read on each run.
void test_null_stores_the_default()
{
	LogContext ctx;
	ScriptVariable var(L"PoolVar", 1.0f, VariableFlags::NONE);
	float pool_default = 7.5f;

	PoolVariableOperation op;
	op.default_value = [&] { return pool_default; };
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.resolve_variable = [&](ExecutionContext &) { return &var; };
	op.analyse_frame = [] { return false; };
	op.run(ctx);
	assert(var.fval == 7.5f);

	pool_default = 2.0f;
	op.run(ctx);
	assert(var.fval == 2.0f);

	RingPool pool({0, 0, 0, 0});
	op.target_kind = PoolVariableOperation::TargetKind::RANGE;
	op.dst_range = pool.range(1, 2, true);
	op.run(ctx);
	assert(pool.values() == (Values{0, 2, 2, 0}));
}
}

int main()
{
	test_new_keys_on_both_sides_allocate_in_1_4_6_order();
	test_compound_assignment_evaluates_the_index_once();
	test_none_target_evaluates_and_sets_nothing();
	test_range_fill_evaluates_once_before_the_target();
	test_range_fill_with_a_bad_range_sets_nothing_but_still_evaluates();
	test_range_copy_equal_size();
	test_range_copy_one_element_and_whole_pool();
	test_range_copy_size_mismatch_warns_and_copies_nothing();
	test_range_copy_bad_bounds_copy_nothing();
	test_range_copy_overlap_forward_and_backward();
	test_range_copy_onto_itself_does_nothing();
	test_range_copy_wrapping_onto_itself_warns_and_copies_nothing();
	test_range_copy_wraps_negative_and_past_the_end_indices();
	test_range_copy_leaves_keys_alone();
	test_filter_entry_target_stores_the_value();
	test_null_stores_the_default();

	LogContext ctx;
	int enter = 0;

	// VARIABLE target:
	ScriptVariable var(L"PoolVar", 0.0f, VariableFlags::NONE);
	PoolVariableOperation op;
	op.expression = std::make_unique<ConstExpr>(7.5f);
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.enter_command = [&] { enter++; };
	op.resolve_variable = [&](ExecutionContext &) {
		// The flush has to come before the target is resolved:
		assert(enter == 1);
		return &var;
	};
	op.analyse_frame = [] { return false; };
	op.run(ctx);
	assert(var.fval == 7.5f);
	assert(enter == 1);

	// POOL target: all slots via get_variable:
	ScriptVariable slots[3] = {
		ScriptVariable(L"S0", 0.0f, VariableFlags::NONE),
		ScriptVariable(L"S1", 0.0f, VariableFlags::NONE),
		ScriptVariable(L"S2", 0.0f, VariableFlags::NONE),
	};
	int accesses = 0;
	PoolVariableOperation pool_op;
	pool_op.expression = std::make_unique<ConstExpr>(7.5f);
	pool_op.target_kind = PoolVariableOperation::TargetKind::POOL;
	pool_op.enter_command = [&] { enter++; };
	pool_op.get_pool_size = [&] {
		assert(enter == 2);
		return 3u;
	};
	pool_op.analyse_frame = [] { return false; };
	pool_op.get_variable = [&](const unsigned i) { accesses++; return &slots[i]; };
	pool_op.run(ctx);
	assert(accesses == 3);
	assert(enter == 2);
	for (const auto &s : slots)
		assert(s.fval == 7.5f);
}