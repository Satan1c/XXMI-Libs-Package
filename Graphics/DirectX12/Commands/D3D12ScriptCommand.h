#pragma once

#include "../../../Script/Commands/ScriptCommand.h"
#include "../D3D12ScriptBackend.h"

namespace xxmi::d3d12 {

// Backend-private command base for DX12 script commands, mirroring
// D3D11ScriptCommand: run() downcasts the generic ExecutionContext to this
// backend's ScriptContext. The dynamic_cast bridge is the documented
// backend-private hierarchy (design Approach 2). Commands land here later;
// this stub makes the folder shape visible.
class D3D12ScriptCommand : public ScriptCommand {
public:
	void run(ExecutionContext &context) final;
	virtual void run(ScriptContext *context) = 0;
};

}
