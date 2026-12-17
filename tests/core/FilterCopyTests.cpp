#include "../../Core/Commands/FilterCopy.h"
#include "../../Core/Runtime/ExecutionContext.h"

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
	int enter = 0, copy_fields = 0, reset_filter = 0;

	ResourceFilterCopyOperation op;
	op.enter_command = [&]() { enter++; };
	op.copy_filter_fields = [&]() {
		// The flush has to come before anything else the command does:
		assert(enter == 1);
		copy_fields++;
	};
	op.reset_filter = [&]() { reset_filter++; };

	op.src_kind = ResourceFilterCopyOperation::SourceKind::FILTER;
	op.run(ctx);
	assert(enter == 1 && copy_fields == 1 && reset_filter == 0);

	op.src_kind = ResourceFilterCopyOperation::SourceKind::EMPTY;
	op.run(ctx);
	assert(enter == 2 && reset_filter == 1);
}