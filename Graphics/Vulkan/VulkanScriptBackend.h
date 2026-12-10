#pragma once

#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Runtime/ScriptRuntime.h"
#include "../Common/GraphicsBackend.h"

namespace xxmi::vulkan {

class ScriptContext final : public ExecutionContext {
public:
	explicit ScriptContext(GraphicsEventType type, const DrawMetadata *draw = nullptr) :
		ExecutionContext({GraphicsApi::Vulkan, type, draw})
	{}
};

// Mirrors the DX12 3-line model: forward to the shared runtime.
inline void RunScript(ScriptProgram &program, ScriptContext &context)
{
	RunScriptProgram(program, context);
}

// Header-only backend: references no Vk* types, so this compiles without the
// Vulkan SDK. Registration is lazy - it happens the first time backend() is
// called, never from a static initializer, so linking this header into the
// portable test binary cannot collide with test registrations.
class VulkanBackend final : public GraphicsBackend {
public:
	GraphicsApi api() const override { return GraphicsApi::Vulkan; }
	const wchar_t *name() const override { return L"Vulkan"; }
	void run_script(void *program, void *context) override
	{
		RunScript(*static_cast<ScriptProgram *>(program),
				*static_cast<ScriptContext *>(context));
	}
};

inline const VulkanBackend &backend()
{
	// The instance is heap-allocated and intentionally leaked: the registry
	// stores the pointer for process lifetime, and a function-local static
	// avoids destruction-order questions at DLL unload.
	static const VulkanBackend &instance = [] {
		const VulkanBackend *b = new VulkanBackend();
		xxmi::BackendRegistry::register_backend(b);
		return *b;
	}();
	return instance;
}

}
