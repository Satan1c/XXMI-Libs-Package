#include "../../Core/Commands/AssignmentCommands.h"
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
	float param = 0.0f;
	bool update_params = false;
	ConstExpr expr(3.5f);

	ParamOverride override_cmd;
	override_cmd.expression = &expr;
	override_cmd.dest = &param;
	override_cmd.update_params = &update_params;
	override_cmd.run(ctx);
	assert(param == 3.5f);
	assert(update_params == true);

	// Same value -> no new update (|= keeps the previous true):
	override_cmd.run(ctx);
	assert(update_params == true);

	// ScriptVariable has no default constructor (ScriptVariable.h:24):
	ScriptVariable var(L"TestVar", 1.0f, VariableFlags::PERSIST);
	bool dirty = false;

	VariableAssignment assign;
	assign.expression = &expr;
	assign.var = &var;
	assign.user_config_dirty = &dirty;
	assign.run(ctx);
	assert(var.fval == 3.5f);
	assert(dirty == true);
}
