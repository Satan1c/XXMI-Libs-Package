#include "../../Core/Commands/ConditionalSlotCopy.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Expressions/Expression.h"

#include <cassert>
#include <string>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	std::vector<std::wstring> logs;
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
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
	int branch_a = 0, branch_b = 0;

	ConstExpr cond_a(1.0f);
	ConstExpr cond_b(0.0f);

	ConditionalSlotCopyOperation op;
	op.branches.push_back({ &cond_b, [&](ExecutionContext &) { branch_b++; } });
	op.branches.push_back({ &cond_a, [&](ExecutionContext &) { branch_a++; } });

	// First branch with a true condition wins (cond_b false, cond_a true):
	op.run(ctx);
	assert(branch_a == 1 && branch_b == 0);

	// No branch taken -> log line, nothing runs:
	ConditionalSlotCopyOperation op2;
	op2.branches.push_back({ &cond_b, [&](ExecutionContext &) { branch_b++; } });
	LogContext ctx2;
	op2.run(ctx2);
	assert(branch_b == 0);
	assert(ctx2.logs.size() == 1);

	// NULL condition = always taken:
	ConditionalSlotCopyOperation op3;
	op3.branches.push_back({ nullptr, [&](ExecutionContext &) { branch_b++; } });
	op3.run(ctx);
	assert(branch_b == 1);
}