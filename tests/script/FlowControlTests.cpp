// FlowControl close-order boundaries: the reverse scan, the stray-else
// no-op, the unclosed-if collapse, and the marker-at-index-0 edge.
#include "../../Core/Runtime/FlowControl.h"
#include "../../Core/Runtime/ScriptProgram.h"
#include "tests/test_support.h"

#include <memory>

using namespace xxmi;

namespace {
struct NoopCommand : ScriptCommand {
	void run(ExecutionContext &) override {}
};
struct TestConditional : NoopCommand, ConditionalBranches {
	explicit TestConditional(const bool else_if = false) : ConditionalBranches(else_if) {}
};
struct TestElse : NoopCommand, ElseMarker {};
}

int main()
{
	// Post-before-pre close: each phase finalises independently:
	{
		const auto outer = std::make_shared<TestConditional>();
		const auto true_cmd = std::make_shared<NoopCommand>();
		const auto false_cmd = std::make_shared<NoopCommand>();
		const auto marker = std::make_shared<TestElse>();
		outer->ini_line = L"if";
		ScriptProgram pre, post;
		pre.commands = {outer, true_cmd, marker, false_cmd};
		post.commands = {outer, true_cmd, marker, false_cmd};

		EXPECT_TRUE(CloseConditionalBranches(post, true));
		EXPECT_TRUE(CloseConditionalBranches(pre, false));
		EXPECT_TRUE(outer->pre_finalised && outer->post_finalised);
		EXPECT_EQ(pre.commands.size(), static_cast<size_t>(1));
		EXPECT_EQ(post.commands.size(), static_cast<size_t>(1));
		EXPECT_TRUE(outer->true_commands_pre->commands == ScriptProgram::Commands{true_cmd});
		EXPECT_TRUE(outer->false_commands_pre->commands == ScriptProgram::Commands{false_cmd});
	}

	// Stray else with no open conditional: returns false, list untouched:
	{
		const auto marker = std::make_shared<TestElse>();
		const auto stray = std::make_shared<NoopCommand>();
		ScriptProgram pre;
		pre.commands = {stray, marker};
		EXPECT_FALSE(CloseConditionalBranches(pre, false));
		EXPECT_EQ(pre.commands.size(), static_cast<size_t>(2));
	}

	// Unclosed if: everything after becomes the true branch, list -> [if]:
	{
		const auto outer = std::make_shared<TestConditional>();
		const auto body = std::make_shared<NoopCommand>();
		outer->ini_line = L"if";
		ScriptProgram pre;
		pre.commands = {outer, body};
		EXPECT_TRUE(CloseConditionalBranches(pre, false));
		EXPECT_EQ(pre.commands.size(), static_cast<size_t>(1));
		EXPECT_TRUE(outer->true_commands_pre->commands == ScriptProgram::Commands{body});
		EXPECT_TRUE(outer->false_commands_pre->commands.empty());
	}

	// Marker at index 0 with the conditional after it: the reverse scan
	// hits the conditional first and returns before reaching the marker,
	// so the conditional finalises and the marker survives. Probe-verified
	// (closed=1, size=2, [0] is the marker):
	{
		const auto marker = std::make_shared<TestElse>();
		const auto outer = std::make_shared<TestConditional>();
		outer->ini_line = L"if";
		ScriptProgram pre;
		pre.commands = {marker, outer};
		bool closed = CloseConditionalBranches(pre, false);
		EXPECT_TRUE(closed);
		EXPECT_EQ(pre.commands.size(), static_cast<size_t>(2));
		EXPECT_TRUE(dynamic_cast<ElseMarker*>(pre.commands[0].get()) != nullptr);
		EXPECT_TRUE(outer->true_commands_pre->commands.empty());
	}

	// Nested else-if chain (regression anchor):
	{
		const auto outer = std::make_shared<TestConditional>();
		const auto inner = std::make_shared<TestConditional>(true);
		const auto body = std::make_shared<NoopCommand>();
		const auto fallback = std::make_shared<NoopCommand>();
		const auto marker = std::make_shared<TestElse>();
		outer->ini_line = L"if";
		inner->ini_line = L"else if";
		ScriptProgram pre;
		pre.commands = {outer, marker, inner, body, marker, fallback};

		EXPECT_TRUE(CloseConditionalBranches(pre, false));
		EXPECT_TRUE(outer->pre_finalised && inner->pre_finalised);
		EXPECT_EQ(pre.commands.size(), static_cast<size_t>(1));
		EXPECT_TRUE(outer->false_commands_pre->commands == ScriptProgram::Commands{inner});
		EXPECT_TRUE(inner->true_commands_pre->commands == ScriptProgram::Commands{body});
		EXPECT_TRUE(inner->false_commands_pre->commands == ScriptProgram::Commands{fallback});
	}

	return 0;
}
