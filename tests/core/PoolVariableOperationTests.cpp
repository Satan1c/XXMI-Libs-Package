#include "../../Core/Commands/PoolVariableOperation.h"
#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Variables/ScriptVariable.h"

#include <cassert>
#include <memory>
#include <string>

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
}

int main()
{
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