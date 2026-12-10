#pragma once

#include "../../Script/Runtime/ExecutionContext.h"

namespace xxmi::vulkan {

class ScriptContext final : public ExecutionContext {
public:
	explicit ScriptContext(GraphicsEventType type, const DrawMetadata *draw = nullptr) :
		ExecutionContext({GraphicsApi::Vulkan, type, draw})
	{}
};

}
