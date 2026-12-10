#include "D3D12ScriptBackend.h"

#include "../../Script/Runtime/ScriptRuntime.h"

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
