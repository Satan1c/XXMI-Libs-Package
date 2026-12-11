#include "../../Core/Commands/AssignmentCommands.h"
#include "../../Core/Commands/FlowCommands.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Variables/ScriptVariable.h"

#include <cassert>
#include <string>

using namespace xxmi;

namespace {
class GatedContext : public ExecutionContext {
public:
	bool enabled;
	int log_calls = 0;

	explicit GatedContext(bool enabled) : enabled(enabled) {}

	bool ScriptLogEnabled() const override { return enabled; }
	void ScriptLog(const wchar_t *) override { log_calls++; }
};

class ConstExpr : public Expression {
public:
	float evaluate(ExecutionContext &) override { return 2.0f; }
};

int formatted = 0;

std::wstring count_format(float)
{
	formatted++;
	return L"2";
}
}

int main()
{
	ConstExpr expr;
	float param = 0.0f;

	ParamOverride override_cmd;
	override_cmd.expression = &expr;
	override_cmd.dest = &param;
	override_cmd.analyse_frame = true;
	override_cmd.format_value = count_format;
	override_cmd.ini_line = L"x = 2";

	// Logging off: the command still runs, but no line or value string is built:
	GatedContext off(false);
	override_cmd.run(off);
	assert(param == 2.0f);
	assert(off.log_calls == 0);
	assert(formatted == 0);

	ScriptVariable var(L"TestVar", 0.0f, VariableFlags::NONE);
	VariableAssignment assign;
	assign.expression = &expr;
	assign.var = &var;
	assign.analyse_frame = true;
	assign.format_value = count_format;
	assign.run(off);
	assert(var.fval == 2.0f);
	assert(off.log_calls == 0);
	assert(formatted == 0);

	SkipCommand skip(L"Skip");
	skip.run(off);
	assert(off.log_calls == 0);

	// Logging on: the same runs emit their lines:
	GatedContext on(true);
	override_cmd.run(on);
	assert(on.log_calls == 2);
	assert(formatted == 1);
}
