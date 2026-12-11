#pragma once

#include <memory>

namespace xxmi {

class ExecutionContext;
class ScriptProgram;

struct ElseMarker {};

class ConditionalBranches {
public:
	explicit ConditionalBranches(bool else_if = false);
	virtual ~ConditionalBranches() = default;

	bool pre_finalised = false;
	bool post_finalised = false;
	bool has_nested_else_if = false;
	const bool is_else_if;

	// The compiler keeps these alive while optimizing registered branch programs.
	std::shared_ptr<ScriptProgram> true_commands_pre;
	std::shared_ptr<ScriptProgram> true_commands_post;
	std::shared_ptr<ScriptProgram> false_commands_pre;
	std::shared_ptr<ScriptProgram> false_commands_post;
};

bool CloseConditionalBranches(ScriptProgram &program, bool post);
ScriptProgram &BranchForPhase(const ExecutionContext &context, ScriptProgram &pre, ScriptProgram &post);

}
