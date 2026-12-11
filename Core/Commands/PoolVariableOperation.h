#pragma once

// Portable pool variable assignment moved from
// Graphics/DirectX11/Commands/CommandList.cpp (PoolVariableOperation:5558,
// SetVariableValue:5534, SetAllPoolVariables:5549). The backend resolves the
// ResourceCopyTarget at parse time and injects a pool-variable accessor.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Expressions/Expression.h"
#include "../../Script/Variables/ScriptVariable.h"

#include <functional>
#include <string>

namespace xxmi {

class PoolVariableOperation : public ScriptCommand {
public:
	Expression *expression;

	// Resolved target kind: one variable or the whole pool:
	enum class TargetKind { VARIABLE, POOL };
	TargetKind target_kind;

	// For VARIABLE: the single variable to set:
	ScriptVariable *var;

	// For POOL: iterate all slots. pool_size + get_variable(slot) are
	// injected by the backend (CustomResourcePool::GetVariable with
	// use_ring_index=true, is_assignment=true):
	unsigned pool_size;
	std::function<ScriptVariable*(unsigned)> get_variable;

	// Injected globals (read at run time):
	bool analyse_frame;
	bool *user_config_dirty;

	// Value formatter for the analyse_frame log line (backend log_float):
	std::function<std::wstring(float)> format_value;

	PoolVariableOperation() :
		expression(nullptr),
		target_kind(TargetKind::VARIABLE),
		var(nullptr),
		pool_size(0),
		analyse_frame(false),
		user_config_dirty(nullptr)
	{}

	void run(ExecutionContext &context) override
	{
		run(context, var, pool_size, analyse_frame);
	}

	// The resolved variable, the pool size and analyse_frame are per-run inputs,
	// so one instance is safe on several threads and under recursion:
	void run(ExecutionContext &context, ScriptVariable *target, unsigned size, bool analyse) const
	{
		const float new_value = expression->evaluate(context);

		switch (target_kind)
		{
		case TargetKind::VARIABLE:
			SetVariableValue(context, target, new_value, analyse);
			return;
		case TargetKind::POOL:
			SetAllPoolVariables(context, new_value, size, analyse);
			return;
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