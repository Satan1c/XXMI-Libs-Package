#pragma once

#include <cstdint>
#include <string>

namespace xxmi {

class ExecutionContext;

class ScriptCommand {
public:
	std::wstring ini_line;

	std::int64_t pre_time_spent = 0;
	std::int64_t post_time_spent = 0;
	unsigned pre_executions = 0;
	unsigned post_executions = 0;
	unsigned profiling_generation = 0;

	virtual ~ScriptCommand() = default;
	virtual void run(ExecutionContext &context) = 0;
};

}
