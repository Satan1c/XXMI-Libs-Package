#pragma once

// Portable assignment commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (ParamOverride:3121, VariableAssignment:3136).
// The param storage comes from the backend seam (RuntimeBackend.h) and the flags from core_state().

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"
#include "../Runtime/RuntimeBackend.h"
#include "../Expressions/Expression.h"
#include "../Expressions/IndexedIniParam.h"
#include "../State/CoreState.h"
#include "../Variables/ScriptVariable.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

namespace xxmi {

class ParamOverride : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	std::size_t slot = 0;    // Core IniParamRef::slot()

	// Value formatter for the analyse_frame log lines.
	// The original used the backend log_float (CommandList.cpp:3131, 3145), which the DX11 parser supplies.
	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		// Resolved on each run, so one instance is safe on several threads and under recursion:
		float *dest = IniParamSlot(slot);
		const float orig = *dest;

		// The original logged "%S\n" (CommandList.cpp:3135); ScriptLog carries
		// the whole line, so the newline belongs to the string:
		context.ScriptLogLine(ini_line);

		float value;
		if (!EvaluateIniParamAssignment(*expression, context, &value))
			return;

		*dest = value;

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  ini param override = " + format_value(*dest) + L"\n").c_str());

		context.update_params |= (*dest != orig);
	}
};

class VariableAssignment : public ScriptCommand {
public:
	std::unique_ptr<Expression> expression;
	ScriptVariable *var = nullptr;

	std::function<std::wstring(float)> format_value;

	void run(ExecutionContext &context) override
	{
		const float orig = var->fval;

		// The original logged "%S\n" (CommandList.cpp:3150):
		context.ScriptLogLine(ini_line);

		var->fval = expression->evaluate(context);

		if (core_state().analysis.analyse_frame && context.ScriptLogEnabled())
			context.ScriptLog((L"  = " + format_value(var->fval) + L"\n").c_str());

		if ((var->flags & VariableFlags::PERSIST) && var->fval != orig)
			core_state().config.user_config_dirty = true;
	}
};

}
