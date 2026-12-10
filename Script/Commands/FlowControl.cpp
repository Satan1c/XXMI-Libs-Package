#include "FlowControl.h"

#include "../Runtime/ExecutionContext.h"

namespace xxmi {

ScriptProgram &BranchForPhase(const ExecutionContext &context, ScriptProgram &pre, ScriptProgram &post)
{
	return context.post ? post : pre;
}

}
