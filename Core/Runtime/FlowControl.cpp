#include "FlowControl.h"

#include "ExecutionContext.h"
#include "ScriptProgram.h"

namespace xxmi {

ConditionalBranches::ConditionalBranches(const bool else_if) :
	is_else_if(else_if),
	true_commands_pre(std::make_shared<ScriptProgram>()),
	true_commands_post(std::make_shared<ScriptProgram>()),
	false_commands_pre(std::make_shared<ScriptProgram>()),
	false_commands_post(std::make_shared<ScriptProgram>())
{
	true_commands_post->post = true;
	false_commands_post->post = true;
	true_commands_pre->ini_section = L"if placeholder";
	true_commands_post->ini_section = L"if placeholder";
	false_commands_pre->ini_section = L"else placeholder";
	false_commands_post->ini_section = L"else placeholder";
}

static bool CloseConditional(ScriptProgram &program, const bool post, const bool has_nested_else_if)
{
	auto &commands = program.commands;
	auto else_pos = commands.end();

	for (auto it = commands.rbegin(); it != commands.rend(); ++it) {
		if (dynamic_cast<ElseMarker*>(it->get()))
			else_pos = it.base() - 1;

		auto *branch = dynamic_cast<ConditionalBranches*>(it->get());
		if (!branch)
			continue;

		bool &finalised = post ? branch->post_finalised : branch->pre_finalised;
		if (finalised)
			continue;

		auto &when_true = post ? *branch->true_commands_post : *branch->true_commands_pre;
		auto &when_false = post ? *branch->false_commands_post : *branch->false_commands_pre;
		when_true.commands.assign(it.base(), else_pos);
		when_true.ini_section = (*it)->ini_line;
		if (else_pos != commands.end()) {
			when_false.commands.assign(else_pos + 1, commands.end());
			when_false.ini_section = (*it)->ini_line + L" <else>";
		}

		commands.erase(it.base(), commands.end());
		finalised = true;
		branch->has_nested_else_if = has_nested_else_if;

		// Else-if is a conditional nested inside the preceding false branch.
		return !branch->is_else_if || CloseConditional(program, post, true);
	}

	return false;
}

bool CloseConditionalBranches(ScriptProgram &program, const bool post)
{
	return CloseConditional(program, post, false);
}

ScriptProgram &BranchForPhase(const ExecutionContext &context, ScriptProgram &pre, ScriptProgram &post)
{
	return context.post ? post : pre;
}

}
