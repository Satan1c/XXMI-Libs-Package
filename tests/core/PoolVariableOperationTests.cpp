#include "Core/Commands/ResourceCommands.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/Variables/Variables.h"

#include <cassert>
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
}

int main()
{
	test_new_keys_on_both_sides_allocate_in_1_4_6_order();
	test_none_target_evaluates_and_sets_nothing();
	test_filter_entry_target_stores_the_value();

	LogContext ctx;

	// VARIABLE target:
	ScriptVariable var(L"PoolVar", 0.0f, VariableFlags::NONE);
	PoolVariableOperation op;
	op.expression = std::make_unique<ConstExpr>(7.5f);
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.resolve_variable = [&](ExecutionContext &) {
		return &var;
	};
	op.analyse_frame = [] { return false; };
	op.run(ctx);
	assert(var.fval == 7.5f);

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
	pool_op.get_pool_size = [&] {
		return 3u;
	};
	pool_op.analyse_frame = [] { return false; };
	pool_op.get_variable = [&](const unsigned i) { accesses++; return &slots[i]; };
	pool_op.run(ctx);
	assert(accesses == 3);
	for (const auto &s : slots)
		assert(s.fval == 7.5f);
}