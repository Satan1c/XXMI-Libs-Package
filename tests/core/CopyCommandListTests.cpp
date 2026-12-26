#include "Core/Commands/ScriptCommands.h"
#include "Core/Runtime/ScriptRuntime.h"

#include <cassert>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
class LogContext : public ExecutionContext {
public:
	std::vector<std::wstring> logs;
	std::vector<std::wstring> warnings;
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
};

class MarkerCommand : public ScriptCommand {
public:
	int *counter;
	explicit MarkerCommand(int *counter) : counter(counter) {}
	void run(ExecutionContext &) override { (*counter)++; }
};

CopyCommandListCommand reference(ExplicitCommandListSection &dst, ExplicitCommandListSection *src, LogContext &ctx)
{
	CopyCommandListCommand copy;
	copy.dst = &dst;
	copy.src = src;
	copy.warn = [&ctx](const wchar_t *message) { ctx.warnings.emplace_back(message); };

	return copy;
}

bool resolves_to(ExplicitCommandListSection &section, ExplicitCommandListSection &expected)
{
	return section.command_list.ResolveCommandList() == &expected.command_list
		&& section.post_command_list.ResolveCommandList() == &expected.post_command_list;
}

// A = ref B follows what B refers to later, and B itself once B is reset.
void test_reference_follows_later_changes()
{
	LogContext ctx;
	ExplicitCommandListSection a, b, first, second;

	reference(b, &first, ctx).run(ctx);
	reference(a, &b, ctx).run(ctx);
	assert(resolves_to(a, first));

	reference(b, &second, ctx).run(ctx);
	assert(resolves_to(a, second));

	reference(b, nullptr, ctx).run(ctx);
	assert(resolves_to(a, b));
	assert(ctx.warnings.empty());
}

// The loop passes through b, which is not the root of c's references.
void test_loop_warns_once_and_recovers()
{
	LogContext ctx;
	ExplicitCommandListSection a, b, c, other;

	reference(b, &a, ctx).run(ctx);
	reference(c, &b, ctx).run(ctx);
	reference(a, &other, ctx).run(ctx);
	assert(resolves_to(c, other));

	CopyCommandListCommand loop = reference(b, &c, ctx);
	loop.run(ctx);
	loop.run(ctx);
	assert(ctx.warnings.size() == 1);
	assert(resolves_to(b, other));
	assert(resolves_to(c, other));

	reference(c, nullptr, ctx).run(ctx);
	loop.run(ctx);
	assert(ctx.warnings.size() == 1);
	assert(resolves_to(b, c));
}
}

int main()
{
	int runs = 0;
	ScriptProgram source;
	source.commands.push_back(std::make_shared<MarkerCommand>(&runs));
	ScriptProgram source_post;
	source_post.commands.push_back(std::make_shared<MarkerCommand>(&runs));

	ExplicitCommandListSection dst_section;
	ExplicitCommandListSection src_section;
	src_section.command_list = source;
	src_section.post_command_list = source_post;

	CopyCommandListCommand copy;
	copy.dst = &dst_section;
	copy.src = &src_section;

	LogContext ctx;
	copy.run(ctx);
	// The section's own copy (verified in scratch), not the local object:
	assert(dst_section.command_list.ResolveCommandList() == &src_section.command_list);
	assert(dst_section.post_command_list.ResolveCommandList() == &src_section.post_command_list);

	// The copy destination has no commands of its own - it resolves to the source,
	// whose commands run:
	ScriptProgram *resolved = dst_section.command_list.ResolveCommandList();
	assert(resolved == &src_section.command_list);
	resolved->commands[0]->run(ctx);
	assert(runs == 1);

	test_reference_follows_later_changes();
	test_loop_warns_once_and_recovers();
}
