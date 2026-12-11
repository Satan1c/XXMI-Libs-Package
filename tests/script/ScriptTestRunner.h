#pragma once

#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Runtime/ScriptRuntime.h"

namespace xxmi::vulkan {

class ScriptContext final : public ExecutionContext {
public:
	explicit ScriptContext(GraphicsEventType type, const DrawMetadata *draw = nullptr) :
		ExecutionContext({GraphicsApi::Vulkan, type, draw})
	{}
};

// Forward to the shared runtime.
inline void RunScript(ScriptProgram &program, ScriptContext &context)
{
	RunScriptProgram(program, context);
}

}
