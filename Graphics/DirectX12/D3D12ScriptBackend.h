#pragma once

#include "../../Script/Runtime/ExecutionContext.h"

struct ID3D12GraphicsCommandList;
struct ID3D12CommandQueue;

namespace xxmi {

class ScriptProgram;

namespace d3d12 {

// Native objects are borrowed from the event handler for the duration of a run.
class ScriptContext final : public ExecutionContext {
public:
	ScriptContext(GraphicsEventType type, const DrawMetadata *draw,
			ID3D12GraphicsCommandList *command_list, ID3D12CommandQueue *queue, bool post);

	ID3D12GraphicsCommandList *const command_list;
	ID3D12CommandQueue *const queue;
};

void RunScript(ScriptProgram &program, ScriptContext &context);

}
}
