#include "../../Core/Commands/AssignmentCommands.h"
#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Variables/ScriptVariable.h"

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
	explicit ConstExpr(const float value) : value(value) {}
	float evaluate(ExecutionContext &) override { return value; }
};
}

int main()
{
	LogContext ctx;
	float *param = IniParamSlot(5);
	*param = 0.0f;

	ParamOverride override_cmd;
	override_cmd.expression = std::make_unique<ConstExpr>(3.5f);
	override_cmd.slot = 5;
	override_cmd.run(ctx);
	assert(*param == 3.5f);
	assert(ctx.update_params == true);

	// Same value -> no new update (|= keeps the previous true):
	override_cmd.run(ctx);
	assert(ctx.update_params == true);

	// A run that changes nothing leaves a fresh context alone:
	LogContext unchanged;
	override_cmd.run(unchanged);
	assert(unchanged.update_params == false);

	// ScriptVariable has no default constructor (ScriptVariable.h:24):
	ScriptVariable var(L"TestVar", 1.0f, VariableFlags::PERSIST);
	core_state().config.user_config_dirty = false;

	VariableAssignment assign;
	assign.expression = std::make_unique<ConstExpr>(3.5f);
	assign.var = &var;
	assign.run(ctx);
	assert(var.fval == 3.5f);
	assert(core_state().config.user_config_dirty == true);

	// Only a persistent variable marks the user config dirty:
	ScriptVariable local(L"Local", 1.0f, VariableFlags::NONE);
	core_state().config.user_config_dirty = false;
	assign.var = &local;
	assign.run(ctx);
	assert(local.fval == 3.5f);
	assert(core_state().config.user_config_dirty == false);
}
