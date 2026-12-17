#pragma once

#include <cstdint>

namespace xxmi {

class ExecutionContext;
class ScriptCommand;
class ScriptProgram;

struct ScriptRunTiming {
	std::int64_t list_start_time = 0;
	std::int64_t cmd_start_time = 0;
	std::int64_t saved_recursive_time = 0;
};

class ScriptRunObserver {
public:
	virtual ~ScriptRunObserver() = default;

	virtual void RecursionLimit(const ScriptProgram &) {}
	virtual void BeginBlock(const ExecutionContext &) {}
	virtual void EndBlock(const ExecutionContext &) {}
	virtual void BeginProgram(ScriptProgram &, ExecutionContext &, ScriptRunTiming &) {}
	virtual void EndProgram(ScriptProgram &, ExecutionContext &, const ScriptRunTiming &) {}
	[[nodiscard]] virtual bool ProfileCommands() const { return false; }
	virtual void BeginCommand(ScriptCommand &, ScriptRunTiming &) {}
	virtual void EndCommand(ScriptCommand &, const ExecutionContext &, const ScriptRunTiming &) {}
};

void RunScriptProgram(ScriptProgram &program, ExecutionContext &context,
		bool recursive = true, ScriptRunObserver *observer = nullptr);

}
