// Both lists of a section run or both skip, whatever the loader does between the two runs.
#include "Core/Runtime/ScriptRuntime.h"
#include "tests/test_support.h"

#include <memory>

using namespace xxmi;

namespace {

// BEGIN gate under test
class TestGate : public PairedLoadGate {
public:
	using PairedLoadGate::PairedLoadGate;

	bool open = false;

protected:
	bool IsReady(ExecutionContext &) override { return open; }
};
// END gate under test

class CountCommand : public ScriptCommand {
public:
	int *runs;

	explicit CountCommand(int *runs) : runs(runs) {}

	void run(ExecutionContext &) override { (*runs)++; }
};

// One section with a gate on both of its lists, as the DLL installs it:
struct Section {
	ScriptProgram pre;
	ScriptProgram post;
	std::shared_ptr<TestGate> gate;
	int pre_runs = 0;
	int post_runs = 0;

	explicit Section(const bool has_pre = true) :
		gate(std::make_shared<TestGate>(has_pre))
	{
		pre.commands.push_back(std::make_shared<CountCommand>(&pre_runs));
		post.commands.push_back(std::make_shared<CountCommand>(&post_runs));
		post.post = true;
		pre.load_gate = gate;
		post.load_gate = gate;
	}

	// Each run gets a context of its own, as the DLL's runs do; the pair's owner supplies the ledger.
	void run_pre(PreSkips &ledger)
	{
		ExecutionContext context;
		context.shared_pre_skips = &ledger;
		RunScriptProgram(pre, context, false, nullptr);
	}

	void run_post(PreSkips &ledger)
	{
		ExecutionContext context;
		context.post = true;
		context.shared_pre_skips = &ledger;
		RunScriptProgram(post, context, false, nullptr);
	}
};

// The loader finishes while a pair is half run, and another pair's pre run is what notices:
void a_gate_that_opens_between_the_runs_skips_both_lists()
{
	Section section;
	PreSkips pair;
	PreSkips other_pair;

	section.run_pre(pair);
	EXPECT_EQ(section.pre_runs, 0);

	section.gate->open = true;
	section.run_pre(other_pair);
	EXPECT_EQ(section.pre_runs, 1);

	section.run_post(pair);
	EXPECT_EQ(section.post_runs, 0);

	section.run_post(other_pair);
	EXPECT_EQ(section.post_runs, 1);
}

// A pre list that reaches the section twice runs its post list twice, and each run follows its own pre run:
void the_same_section_twice_in_one_pre_list_pairs_each_run()
{
	Section section;
	PreSkips pair;

	section.run_pre(pair);
	section.gate->open = true;
	section.run_pre(pair);
	EXPECT_EQ(section.pre_runs, 1);

	section.run_post(pair);
	section.run_post(pair);
	EXPECT_EQ(section.post_runs, 1);
}

// "if $a / run = Section / endif" in the pre list only: the skip is never taken by a post run.
void a_pre_run_the_script_leaves_unpaired_does_not_touch_a_later_pair()
{
	Section section;
	PreSkips unpaired;
	PreSkips later;

	section.run_pre(unpaired);
	section.gate->open = true;

	section.run_pre(later);
	section.run_post(later);
	EXPECT_EQ(section.pre_runs, 1);
	EXPECT_EQ(section.post_runs, 1);
}

// Pairs half run at once, as on several threads or in nested runs:
void pairs_at_once_keep_their_own_skips()
{
	Section section;
	PreSkips first;
	PreSkips second;
	PreSkips third;

	section.run_pre(first);
	section.run_pre(second);
	section.gate->open = true;
	section.run_pre(third);

	section.run_post(second);
	section.run_post(first);
	EXPECT_EQ(section.post_runs, 0);

	section.run_post(third);
	EXPECT_EQ(section.pre_runs, 1);
	EXPECT_EQ(section.post_runs, 1);
}

// The post list follows its pre list, so a gate that closes after the pre ran does not hold the post list back:
void a_gate_that_closes_after_the_pre_run_still_runs_the_post_list()
{
	Section section;
	PreSkips pair;

	section.gate->open = true;
	section.run_pre(pair);
	section.gate->open = false;
	section.run_post(pair);

	EXPECT_EQ(section.pre_runs, 1);
	EXPECT_EQ(section.post_runs, 1);
}

// A shader regex can link a pre list into a section whose gate was built without one:
void a_pre_list_linked_after_the_gate_was_built_still_pairs()
{
	Section section(false);
	PreSkips pair;

	section.run_pre(pair);
	section.gate->open = true;
	section.run_post(pair);

	EXPECT_EQ(section.pre_runs, 0);
	EXPECT_EQ(section.post_runs, 0);
}

// Without a pre list the post list is held back by the gate alone:
void a_section_without_a_pre_list_gates_its_post_list_directly()
{
	Section section(false);
	PreSkips pair;

	section.run_post(pair);
	EXPECT_EQ(section.post_runs, 0);

	section.gate->open = true;
	section.run_post(pair);
	EXPECT_EQ(section.post_runs, 1);
}

// Lists run together in one context share the context's own ledger:
void lists_run_in_one_context_pair_through_its_own_ledger()
{
	Section section;
	ExecutionContext context;

	RunScriptProgram(section.pre, context, false, nullptr);
	section.gate->open = true;
	context.post = true;
	RunScriptProgram(section.post, context, false, nullptr);

	EXPECT_EQ(section.pre_runs, 0);
	EXPECT_EQ(section.post_runs, 0);
}

}

int main()
{
	a_gate_that_opens_between_the_runs_skips_both_lists();
	the_same_section_twice_in_one_pre_list_pairs_each_run();
	a_pre_run_the_script_leaves_unpaired_does_not_touch_a_later_pair();
	pairs_at_once_keep_their_own_skips();
	a_gate_that_closes_after_the_pre_run_still_runs_the_post_list();
	a_pre_list_linked_after_the_gate_was_built_still_pairs();
	a_section_without_a_pre_list_gates_its_post_list_directly();
	lists_run_in_one_context_pair_through_its_own_ledger();

	return 0;
}
