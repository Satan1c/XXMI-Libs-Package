#include "../../Core/Commands/FlowCommands.h"
#include "../../Script/Runtime/ExecutionContext.h"

#include <cassert>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	std::vector<std::wstring> logs;
	int skip_draw_calls = 0;

	bool SkipDraw() override { skip_draw_calls++; return true; }
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
};
}

int main()
{
	LogContext ctx;
	SkipCommand skip(L"TestSkip");
	skip.run(ctx);
	assert(ctx.skip_draw_calls == 1);
	assert(ctx.logs.size() == 1 && ctx.logs[0] == L"[TestSkip] handling = skip\n");

	LogContext ctx2;
	AbortCommand abort_cmd(L"TestAbort");
	abort_cmd.run(ctx2);
	assert(ctx2.aborted == true);
	assert(ctx2.logs.size() == 1 && ctx2.logs[0] == L"[TestAbort] handling = abort\n");
}
