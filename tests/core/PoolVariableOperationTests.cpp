#include "../../Core/Commands/PoolVariableOperation.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Variables/ScriptVariable.h"

#include <cassert>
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
	ConstExpr(float value) : value(value) {}
	float evaluate(ExecutionContext &) override { return value; }
};
}

int main()
{
	LogContext ctx;
	ConstExpr expr(7.5f);

	// VARIABLE target:
	ScriptVariable var(L"PoolVar", 0.0f, VariableFlags::NONE);
	PoolVariableOperation op;
	op.expression = &expr;
	op.target_kind = PoolVariableOperation::TargetKind::VARIABLE;
	op.var = &var;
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
	pool_op.expression = &expr;
	pool_op.target_kind = PoolVariableOperation::TargetKind::POOL;
	pool_op.pool_size = 3;
	pool_op.get_variable = [&](unsigned i) { accesses++; return &slots[i]; };
	pool_op.run(ctx);
	assert(accesses == 3);
	for (auto &s : slots)
		assert(s.fval == 7.5f);
}