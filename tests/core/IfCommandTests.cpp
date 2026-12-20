#include "Core/Commands/ScriptCommands.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "tests/support/RuntimeBackendStubs.h"

#include <cassert>
#include <string>
#include <vector>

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
	explicit ConstExpr(const float value) : value(value) {}
	float evaluate(ExecutionContext &) override { return value; }
};

class MarkerCommand : public ScriptCommand {
public:
	int *counter;
	explicit MarkerCommand(int *counter) : counter(counter) {}
	void run(ExecutionContext &) override { (*counter)++; }
};

class CountingObserver : public ScriptRunObserver {
public:
	int commands = 0;
	[[nodiscard]] bool ProfileCommands() const override { return true; }
	void BeginCommand(ScriptCommand &, ScriptRunTiming &) override { commands++; }
};

// 1.4.6 ran both branches through the observer, so profiling times their commands:
void test_observer_sees_commands_in_both_branches(IfCommand &cmd)
{
	CountingObserver observer;
	test::SetScriptObserver(&observer);
	LogContext ctx;

	cmd.expression = std::make_unique<ConstExpr>(1.0f);
	cmd.run(ctx);
	assert(observer.commands == 1);

	cmd.expression = std::make_unique<ConstExpr>(0.0f);
	cmd.run(ctx);
	assert(observer.commands == 2);

	test::SetScriptObserver(nullptr);
}
}

int main()
{
	int runs = 0;
	ScriptProgram true_list, false_list;
	true_list.commands.push_back(std::make_shared<MarkerCommand>(&runs));
	false_list.commands.push_back(std::make_shared<MarkerCommand>(&runs));

	ConstExpr cond(1.0f);
	IfCommand cmd(L"TestIf");
	cmd.expression = std::make_unique<ConstExpr>(1.0f);
	cmd.true_commands_pre = std::make_shared<ScriptProgram>(true_list);
	cmd.true_commands_post = std::make_shared<ScriptProgram>();
	cmd.false_commands_pre = std::make_shared<ScriptProgram>(false_list);
	cmd.false_commands_post = std::make_shared<ScriptProgram>();

	LogContext ctx;
	cmd.run(ctx);
	assert(runs == 1);
	assert(ctx.logs.size() == 2 && ctx.logs[0] == L": true {\n");

	runs = 0;
	cmd.expression = std::make_unique<ConstExpr>(0.0f);
	cmd.run(ctx);
	assert(runs == 1);
	assert(ctx.logs.back() == L"} endif\n");
	assert(ctx.extra_indent == 0);

	test_observer_sees_commands_in_both_branches(cmd);
}