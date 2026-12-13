#pragma once

// Portable pool variable assignment moved from
// Graphics/DirectX11/Commands/CommandList.cpp (PoolVariableOperation:5558,
// SetVariableValue:5534, SetAllPoolVariables:5549). The backend resolves the
// ResourceCopyTarget at parse time and injects a pool-variable accessor.

#include "ScriptCommand.h"
#include "ContextAction.h"
#include "../Runtime/ExecutionContext.h"
#include "../Expressions/Expression.h"
#include "../Variables/ScriptVariable.h"

#include <functional>
#include <memory>
#include <string>

namespace xxmi {

class PoolVariableOperation : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;

	// Resolved target kind: one variable or the whole pool:
	enum class TargetKind { VARIABLE, POOL };
	TargetKind target_kind = TargetKind::VARIABLE;

	ContextAction enter_command;  // EnterD3D11Command(context, false): flush the pending binds

	// For VARIABLE: the single variable to set,
	// resolved on each run (dst.GetPoolVariable(state, true)):
	std::function<ScriptVariable*(ExecutionContext &)> resolve_variable;

	// For POOL: iterate all slots. The size is read on each run;
	// get_variable(slot) is CustomResourcePool::GetVariable with use_ring_index=true, is_assignment=true:
	std::function<unsigned()> get_pool_size;
	std::function<ScriptVariable*(unsigned)> get_variable;

	// Injected globals (read at run time):
	std::function<bool()> analyse_frame;
	bool *user_config_dirty = nullptr;

	// Value formatter for the analyse_frame log line (backend log_float):
	std::function<std::wstring(float)> format_value;

	// The resolved variable, the pool size and analyse_frame are per-run inputs,
	// so one instance is safe on several threads and under recursion:
	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		const bool analyse = analyse_frame();

		// The target is resolved before the expression runs, as the original did:
		switch (target_kind)
		{
		case TargetKind::VARIABLE: {
			ScriptVariable *target = resolve_variable(context);
			SetVariableValue(context, target, expression->evaluate(context), analyse);
			return;
		}
		case TargetKind::POOL: {
			const unsigned size = get_pool_size();
			SetAllPoolVariables(context, expression->evaluate(context), size, analyse);
			return;
		}
		}
	}

private:
	void SetVariableValue(ExecutionContext &context, ScriptVariable *dst, float value, bool analyse) const
	{
		const float orig = dst->fval;

		// The original logged "%S\n" (CommandList.cpp:5547):
		context.ScriptLogLine(ini_line);

		dst->fval = value;

		if (analyse && context.ScriptLogEnabled())
			context.ScriptLog((L"  = " + format_value(dst->fval) + L"\n").c_str());

		if ((dst->flags & VariableFlags::PERSIST) && dst->fval != orig && user_config_dirty)
			*user_config_dirty = true;
	}

	void SetAllPoolVariables(ExecutionContext &context, float value, unsigned size, bool analyse) const
	{
		for (unsigned slot_index = 0; slot_index < size; ++slot_index)
			SetVariableValue(context, get_variable(slot_index), value, analyse);
	}
};

}