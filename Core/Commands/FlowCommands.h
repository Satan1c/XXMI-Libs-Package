#pragma once

// Portable control-flow commands moved from Graphics/DirectX11/Commands/CommandList.cpp
// (SkipCommand, AbortCommand).
// Logging routes through the ExecutionContext::ScriptLog hook
// (wide string) so no D3D context is required.

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"

#include <string>

namespace xxmi {

class SkipCommand : public ScriptCommand {
public:
	std::wstring ini_section;

	explicit SkipCommand(std::wstring section) :
		ini_section(std::move(section))
	{}

	void run(ExecutionContext &context) override
	{
		if (context.ScriptLogEnabled())
			context.ScriptLog((L"[" + ini_section + L"] handling = skip\n").c_str());

		if (!context.SkipDraw() && context.ScriptLogEnabled())
			context.ScriptLog(L"  No active draw call to skip\n");
	}
};

class AbortCommand : public ScriptCommand {
public:
	std::wstring ini_section;

	explicit AbortCommand(std::wstring section) :
		ini_section(std::move(section))
	{}

	void run(ExecutionContext &context) override
	{
		if (context.ScriptLogEnabled())
			context.ScriptLog((L"[" + ini_section + L"] handling = abort\n").c_str());

		context.aborted = true;
	}
};

}
