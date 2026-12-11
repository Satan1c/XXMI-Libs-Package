#include "../../Core/Commands/ResetPerFrameLimits.h"
#include "../../Script/Runtime/ExecutionContext.h"

#include <cassert>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	void ScriptLog(const wchar_t *) override {}
};
}

int main()
{
	LogContext ctx;

	int shader_executions = 5;
	int resource_copies = 3;

	ResetPerFrameLimitsCommand cmd;
	cmd.shader_executions = &shader_executions;
	cmd.resource_copies = &resource_copies;
	cmd.run(ctx);
	assert(shader_executions == 0);
	assert(resource_copies == 0);

	// Null counters are skipped without crashing:
	ResetPerFrameLimitsCommand empty;
	empty.run(ctx);
}
