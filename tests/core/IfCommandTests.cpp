#include "../../Core/Commands/IfCommand.h"
#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Runtime/ScriptProgram.h"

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

class CountingObserver : public ScriptRunObserver {
public:
	int programs = 0;
	int blocks = 0;
	void BeginProgram(ScriptProgram &, ExecutionContext &, ScriptRunTiming &) override { programs++; }
	void BeginBlock(const ExecutionContext &) override { blocks++; }
};

class MarkerCommand : public ScriptCommand {
public:
	int *counter;
	explicit MarkerCommand(int *counter) : counter(counter) {}
	void run(ExecutionContext &) override { (*counter)++; }
};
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

	// A nested branch is observed as a program of its own, but not as a recursion block:
	runs = 0;
	CountingObserver observer;
	RunIf(ctx, cond, cmd, L"TestIf", L"if", &observer);
	assert(runs == 1 && observer.programs == 1 && observer.blocks == 0);
}