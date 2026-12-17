#include "ScriptRuntime.h"

#include "ExecutionContext.h"
#include "ScriptProgram.h"

namespace xxmi {

void RunScriptProgram(ScriptProgram &program, ExecutionContext &context,
		const bool recursive, ScriptRunObserver *observer)
{
	constexpr int max_recursion = 256;
	ScriptProgram &resolved = *program.ResolveCommandList();
	ScriptRunTiming timing;

	if (context.recursion > max_recursion) {
		if (observer)
			observer->RecursionLimit(resolved);
		return;
	}

	if (resolved.commands.empty())
		return;

	if (resolved.load_gate && !resolved.load_gate->Allows(context, resolved.post))
		return;

	if (recursive) {
		if (observer)
			observer->BeginBlock(context);
		context.recursion++;
	}

	if (observer)
		observer->BeginProgram(resolved, context, timing);

	const bool profile_commands = observer && observer->ProfileCommands();
	for (auto i = resolved.commands.begin(); i != resolved.commands.end() && !context.aborted; ++i) {
		if (profile_commands)
			observer->BeginCommand(**i, timing);
		(*i)->run(context);
		if (profile_commands)
			observer->EndCommand(**i, context, timing);
	}

	if (observer)
		observer->EndProgram(resolved, context, timing);

	if (recursive) {
		context.recursion--;
		if (observer)
			observer->EndBlock(context);
	}
}

}
