#include "D3D12ScriptCommand.h"

namespace xxmi::d3d12 {

void D3D12ScriptCommand::run(ExecutionContext &context)
{
	run(&dynamic_cast<ScriptContext &>(context));
}

}
