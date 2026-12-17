#include "../../Core/Commands/PoolCopyOperation.h"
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
	int enter = 0, invalidate = 0, copy_pool = 0, reset_res = 0, reset_var = 0, reset_pool = 0;

	auto wire = [&]() {
		PoolCopyOperation op;
		op.enter_command = [&]() { enter++; };
		op.invalidate_resolved = [&]() {
			// The flush has to come before anything else the command does:
			assert(enter == invalidate + 1);
			invalidate++;
		};
		op.copy_pool_to_pool = [&]() { copy_pool++; };
		op.reset_elements_resource = [&]() { reset_res++; };
		op.reset_elements_variable = [&]() { reset_var++; };
		op.reset_pool = [&]() { reset_pool++; };
		return op;
	};

	{
		auto op = wire();
		op.src_kind = PoolCopyOperation::SourceKind::POOL;
		op.run(ctx);
		assert(enter == 1 && invalidate == 1 && copy_pool == 1);
	}
	{
		auto op = wire();
		op.src_kind = PoolCopyOperation::SourceKind::EMPTY;
		op.empty_dst_mode = PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_RESOURCE;
		op.run(ctx);
		assert(reset_res == 1);
	}
	{
		auto op = wire();
		op.src_kind = PoolCopyOperation::SourceKind::EMPTY;
		op.empty_dst_mode = PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_VARIABLE;
		op.run(ctx);
		assert(reset_var == 1);
	}
	{
		auto op = wire();
		op.src_kind = PoolCopyOperation::SourceKind::EMPTY;
		op.empty_dst_mode = PoolCopyOperation::EmptyDstMode::RESET_POOL;
		op.run(ctx);
		assert(reset_pool == 1);
	}
}
