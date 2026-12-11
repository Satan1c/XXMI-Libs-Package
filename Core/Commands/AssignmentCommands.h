#pragma once

// Portable assignment commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (ParamOverride:3121, VariableAssignment:3136). The DX11 globals they touch
// (iniParams, user_config_dirty, analyse_frame) are injected: the command
// writes through a float* the backend points at the right storage.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Expressions/Expression.h"
#include "../../Script/Variables/ScriptVariable.h"

#include <functional>
#include <string>

namespace xxmi {

class ParamOverride : public ScriptCommand {
public:
	Expression *expression;
	float *dest;             // &G->iniParams[idx][component] via Core IniParamRef::slot()
	bool analyse_frame;      // G->analyse_frame, read at run time
	bool *update_params;     // &state->update_params

	ParamOverride() :
		expression(nullptr),
		dest(nullptr),
		analyse_frame(false),
		update_params(nullptr)
	{}

	// Value formatter for the analyse_frame log lines (the original uses the
	// backend log_float, CommandList.cpp:3131, 3145). The DX11 adapter
	// supplies log_float; the default keeps the line shape portable.
	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		run(context, dest, update_params, analyse_frame);
	}

	// The destination slot and flags are per-run inputs.
	// The backend resolves them on each run,
	// so one instance is safe on several threads and under recursion:
	void run(ExecutionContext &context, float *slot, bool *update, bool analyse) const
	{
		const float orig = *slot;

		// The original logged "%S\n" (CommandList.cpp:3135); ScriptLog carries
		// the whole line, so the newline belongs to the string:
		context.ScriptLogLine(ini_line);

		*slot = expression->evaluate(context);

		if (analyse && context.ScriptLogEnabled())
			context.ScriptLog((L"  ini param override = " + format_value(*slot) + L"\n").c_str());

		if (update)
			*update |= (*slot != orig);
	}
};

class VariableAssignment : public ScriptCommand {
public:
	Expression *expression;
	ScriptVariable *var;
	bool analyse_frame;
	bool *user_config_dirty;

	std::function<std::wstring(float)> format_value;

	VariableAssignment() :
		expression(nullptr),
		var(nullptr),
		analyse_frame(false),
		user_config_dirty(nullptr)
	{}

	void run(ExecutionContext &context) override
	{
		run(context, analyse_frame);
	}

	// analyse_frame is a per-run input, see ParamOverride:
	void run(ExecutionContext &context, bool analyse) const
	{
		const float orig = var->fval;

		// The original logged "%S\n" (CommandList.cpp:3150):
		context.ScriptLogLine(ini_line);

		var->fval = expression->evaluate(context);

		if (analyse && context.ScriptLogEnabled())
			context.ScriptLog((L"  = " + format_value(var->fval) + L"\n").c_str());

		if ((var->flags & VariableFlags::PERSIST) && var->fval != orig && user_config_dirty)
			*user_config_dirty = true;
	}
};

}
