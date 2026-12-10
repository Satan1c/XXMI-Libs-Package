#pragma once

// Portable per-frame limit reset moved from
// Graphics/DirectX11/Commands/CommandList.cpp (ResetPerFrameLimitsCommand:1107).
// The backend injects pointers to the shader/resource counters.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"

#include <string>

namespace xxmi {

class ResetPerFrameLimitsCommand : public ScriptCommand {
public:
	int *shader_executions;  // &shader->executions_this_frame, or nullptr
	int *resource_copies;    // &resource->copies_this_frame, or nullptr

	ResetPerFrameLimitsCommand() :
		shader_executions(nullptr),
		resource_copies(nullptr)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp:1109):
		context.ScriptLog((ini_line + L"\n").c_str());

		if (shader_executions)
			*shader_executions = 0;

		if (resource_copies)
			*resource_copies = 0;
	}
};

}
