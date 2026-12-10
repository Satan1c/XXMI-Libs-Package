#include "D3D12ScriptBackend.h"

#include "../../Script/Runtime/ScriptRuntime.h"

#include "../Common/GraphicsBackend.h"

namespace xxmi::d3d12 {

ScriptContext::ScriptContext(GraphicsEventType type, const DrawMetadata *draw,
		ID3D12GraphicsCommandList *command_list, ID3D12CommandQueue *queue, bool post) :
	ExecutionContext({GraphicsApi::DirectX12, type, draw}),
	command_list(command_list),
	queue(queue)
{
	this->post = post;
}

void RunScript(ScriptProgram &program, ScriptContext &context)
{
	RunScriptProgram(program, context);
}

}

namespace xxmi::d3d12 {
namespace {

class D3D12Backend final : public xxmi::GraphicsBackend {
public:
	xxmi::GraphicsApi api() const override { return xxmi::GraphicsApi::DirectX12; }
	const wchar_t *name() const override { return L"D3D12"; }
	void run_script(void *program, void *context) override
	{
		// Same forward as the free RunScript above; the downcast
		// accepts the void pointers from the GraphicsBackend contract.
		RunScript(*static_cast<ScriptProgram *>(program),
				*static_cast<ScriptContext *>(context));
	}
};

const D3D12Backend d3d12_backend;

const bool d3d12_registered = [] {
	xxmi::BackendRegistry::register_backend(&d3d12_backend);
	return true;
}();

}
}
