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
	int copy_fields = 0, reset_filter = 0;

	ResourceFilterCopyOperation op;
	op.copy_filter_fields = [&]() {
		copy_fields++;
	};
	op.reset_filter = [&]() { reset_filter++; };

	op.src_kind = ResourceFilterCopyOperation::SourceKind::FILTER;
	op.run(ctx);
	assert(copy_fields == 1 && reset_filter == 0);

	op.src_kind = ResourceFilterCopyOperation::SourceKind::EMPTY;
	op.run(ctx);
	assert(reset_filter == 1);
}