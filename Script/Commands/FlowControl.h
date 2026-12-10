#pragma once

namespace xxmi {

class ExecutionContext;
class ScriptProgram;

ScriptProgram &BranchForPhase(const ExecutionContext &context, ScriptProgram &pre, ScriptProgram &post);

}
