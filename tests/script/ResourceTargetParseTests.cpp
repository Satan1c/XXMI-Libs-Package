#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring mod_namespace = L"mod";

bool Parse(RecordingParseEnvironment &env, const std::wstring &text, const bool is_source, ParsedResourceTarget *out,
		const bool allow_range = false, const std::wstring *ns = &mod_namespace)
{
	return ParseResourceTarget(text.c_str(), is_source, ns, nullptr, true, allow_range, env, out);
}

}

static void TestPipelineSlots()
{
	RecordingParseEnvironment env;
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"vb3", true, &target));
	EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::VERTEX_BUFFER);
	EXPECT_EQ(target.spec.slot, 3u);

	ParsedResourceTarget render_target;
	EXPECT_TRUE(Parse(env, L"o7", false, &render_target));
	EXPECT_TRUE(render_target.spec.type == ResourceCopyTargetType::RENDER_TARGET);
	EXPECT_EQ(render_target.spec.slot, 7u);

	ParsedResourceTarget shader_resource;
	EXPECT_TRUE(Parse(env, L"ps-t127", true, &shader_resource));
	EXPECT_TRUE(shader_resource.spec.type == ResourceCopyTargetType::SHADER_RESOURCE);
	EXPECT_TRUE(shader_resource.spec.shader_type == L'p');
	EXPECT_EQ(shader_resource.spec.slot, 127u);

	ParsedResourceTarget unordered;
	EXPECT_TRUE(Parse(env, L"cs-u7", false, &unordered));
	EXPECT_TRUE(unordered.spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW);

	ParsedResourceTarget constants;
	EXPECT_TRUE(Parse(env, L"vs-cb13", true, &constants));
	EXPECT_TRUE(constants.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER);
	EXPECT_EQ(constants.spec.slot, 13u);

	ParsedResourceTarget index_buffer;
	EXPECT_TRUE(Parse(env, L"ib", false, &index_buffer));
	EXPECT_TRUE(index_buffer.spec.type == ResourceCopyTargetType::INDEX_BUFFER);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPipelineSlotsRejected()
{
	RecordingParseEnvironment env;
	const wchar_t *rejected_everywhere[] = {
		L"x", L"vb32", L"o8", L"so4", L"ps-t128", L"vs-u1", L"zs-t0", L"ps-t", L"ps-t1x", L"vb-1", L"bogus",
	};

	for (const wchar_t *text : rejected_everywhere) {
		ParsedResourceTarget target;
		EXPECT_TRUE(!Parse(env, text, true, &target));
		ParsedResourceTarget destination;
		EXPECT_TRUE(!Parse(env, text, false, &destination));
	}

	// Source-only names are accepted on the right-hand side and refused on the left.
	ParsedResourceTarget source;
	EXPECT_TRUE(Parse(env, L"null", true, &source));
	EXPECT_TRUE(source.spec.type == ResourceCopyTargetType::EMPTY);
	ParsedResourceTarget destination;
	EXPECT_TRUE(!Parse(env, L"null", false, &destination));

	ParsedResourceTarget back_buffer;
	EXPECT_TRUE(Parse(env, L"bb", true, &back_buffer));
	EXPECT_TRUE(back_buffer.spec.forbid_view_cache);
}

static void TestCustomResourceLookupOrder()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];
	env.resources[L"resource\\mod\\foo"];
	env.resources[L"resourcebar"];

	ParsedResourceTarget namespaced;
	EXPECT_TRUE(Parse(env, L"resourcefoo", true, &namespaced, false));
	EXPECT_TRUE(namespaced.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(namespaced.spec.custom_resource_name == L"resource\\mod\\foo");
	EXPECT_TRUE(namespaced.custom_resource == &env.resources[L"resource\\mod\\foo"]);

	ParsedResourceTarget plain;
	EXPECT_TRUE(Parse(env, L"resourcebar", true, &plain, false));
	EXPECT_TRUE(plain.spec.custom_resource_name == L"resourcebar");
	EXPECT_TRUE(plain.custom_resource == &env.resources[L"resourcebar"]);

	ParsedResourceTarget unknown;
	EXPECT_TRUE(!Parse(env, L"resourcemissing", true, &unknown));
}

static void TestResourceMembers()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];

	ParsedResourceTarget size;
	EXPECT_TRUE(Parse(env, L"resourcefoo->size", true, &size));
	EXPECT_TRUE(size.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_SIZE);
	EXPECT_TRUE(size.custom_resource == &env.resources[L"resourcefoo"]);

	ParsedResourceTarget hash;
	EXPECT_TRUE(Parse(env, L"resourcefoo->hashregion(1, 2)", true, &hash));
	EXPECT_TRUE(hash.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH);
	EXPECT_EQ(env.cache_read_notes.size(), 1u);
	EXPECT_TRUE(env.cache_read_notes[0].evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH);

	ParsedResourceTarget wrong_arity;
	EXPECT_TRUE(!Parse(env, L"resourcefoo->hashregion(1)", true, &wrong_arity));
	EXPECT_EQ(env.cache_read_notes.size(), 1u);
}

static void TestPools()
{
	RecordingParseEnvironment env;
	env.pools[L"poolfoo"];
	env.pools[L"poolstatic"];
	env.static_pools.insert(L"poolstatic");

	ParsedResourceTarget whole;
	EXPECT_TRUE(Parse(env, L"poolfoo", true, &whole));
	EXPECT_TRUE(whole.spec.type == ResourceCopyTargetType::POOL);
	EXPECT_TRUE(whole.pool == &env.pools[L"poolfoo"]);

	ParsedResourceTarget fixed;
	EXPECT_TRUE(Parse(env, L"poolstatic[2]", false, &fixed));
	EXPECT_TRUE(fixed.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(fixed.custom_resource == &env.static_resource);
	EXPECT_EQ(env.static_resource_calls.size(), 1u);
	EXPECT_TRUE(env.static_resource_calls[0].is_assignment);
	EXPECT_EQ(fixed.static_pool_index.value(), 2.0f);

	ParsedResourceTarget fixed_variable;
	fixed_variable.spec.evaluation_mode = ResourceCopyTargetEvaluationMode::VARIABLE;
	EXPECT_TRUE(Parse(env, L"poolstatic[-1]", false, &fixed_variable));
	EXPECT_TRUE(fixed_variable.pool_variable == &env.static_variable);
	EXPECT_EQ(fixed_variable.static_pool_index.value(), -1.0f);

	ParsedResourceTarget dynamic;
	EXPECT_TRUE(Parse(env, L"poolfoo[$i]", true, &dynamic));
	EXPECT_TRUE(dynamic.pool_dynamic_index != nullptr);
	EXPECT_TRUE(!dynamic.static_pool_index);

	ParsedResourceTarget full_destination;
	EXPECT_TRUE(Parse(env, L"poolfoo[*]", false, &full_destination));
	EXPECT_TRUE(full_destination.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE);
	ParsedResourceTarget full_source;
	EXPECT_TRUE(!Parse(env, L"poolfoo[*]", true, &full_source));

	ParsedResourceTarget unknown;
	EXPECT_TRUE(!Parse(env, L"poolmissing", true, &unknown));
	ParsedResourceTarget bad_static_index;
	EXPECT_TRUE(!Parse(env, L"poolstatic[$i]", true, &bad_static_index));
}

static void TestPoolLastFrame()
{
	RecordingParseEnvironment env;
	env.pools[L"poolfoo"];
	env.pools[L"poolstatic"];
	env.static_pools.insert(L"poolstatic");

	// The index travels as the pool index, never as a member argument:
	ParsedResourceTarget variable_index;
	EXPECT_TRUE(Parse(env, L"poolfoo[$i]->lastframe", true, &variable_index));
	EXPECT_TRUE(variable_index.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_LAST_FRAME);
	EXPECT_EQ(EvaluateParsed(*variable_index.pool_dynamic_index), 3.0f);
	EXPECT_TRUE(!variable_index.member_args[0].expression);

	ParsedResourceTarget literal_index;
	EXPECT_TRUE(Parse(env, L"poolfoo[1]->lastframe", true, &literal_index));
	EXPECT_EQ(EvaluateParsed(*literal_index.pool_dynamic_index), 1.0f);

	ParsedResourceTarget static_index;
	EXPECT_TRUE(Parse(env, L"poolstatic[2]->lastframe", true, &static_index));
	EXPECT_TRUE(static_index.custom_resource == &env.static_resource);
	EXPECT_EQ(env.static_resource_calls.at(0).index, 2.0f);

	ParsedResourceTarget no_index;
	EXPECT_TRUE(!Parse(env, L"poolfoo->lastframe", true, &no_index));
}

static void TestRanges()
{
	RecordingParseEnvironment env;
	env.pools[L"poolfoo"];

	ParsedResourceTarget refused;
	EXPECT_TRUE(!Parse(env, L"poolfoo[$a:$b]", true, &refused));

	ParsedResourceTarget pool_range;
	EXPECT_TRUE(Parse(env, L"poolfoo[$a:$b]", true, &pool_range, true));
	EXPECT_TRUE(pool_range.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE);
	EXPECT_TRUE(pool_range.range_start && pool_range.range_end);

	ParsedResourceTarget slot_range;
	EXPECT_TRUE(Parse(env, L"ps-t[$a:$b]", true, &slot_range, true));
	EXPECT_TRUE(slot_range.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE);

	ParsedResourceTarget vertex_range;
	EXPECT_TRUE(!Parse(env, L"vb[$a:$b]", true, &vertex_range, true));

	ParsedResourceTarget bad_bound;
	EXPECT_TRUE(!Parse(env, L"ps-t[$a:$missing]", true, &bad_bound, true));
	EXPECT_TRUE(!bad_bound.range_start && !bad_bound.range_end);
}

static void TestPoolVariableRanges()
{
	RecordingParseEnvironment env;
	env.pools[L"poolfoo"];
	env.pools[L"pool\\mod\\foo"];

	ParsedResourceTarget refused;
	EXPECT_TRUE(!Parse(env, L"$poolfoo[$a:$b]", true, &refused));

	ParsedResourceTarget range;
	EXPECT_TRUE(Parse(env, L"$poolfoo[$a:$b]", true, &range, true));
	EXPECT_TRUE(range.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(range.spec.type == ResourceCopyTargetType::POOL);
	EXPECT_TRUE(range.range_start && range.range_end);

	ParsedResourceTarget namespaced;
	EXPECT_TRUE(Parse(env, L"$pool\\mod\\foo[$a:$b]", true, &namespaced, true));
	EXPECT_TRUE(namespaced.pool == &env.pools[L"pool\\mod\\foo"]);
	EXPECT_TRUE(namespaced.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);

	// Open or unparsable bounds stay a syntax error:
	ParsedResourceTarget open_start;
	EXPECT_TRUE(!Parse(env, L"$poolfoo[:$b]", true, &open_start, true));
	ParsedResourceTarget open_end;
	EXPECT_TRUE(!Parse(env, L"$poolfoo[$a:]", true, &open_end, true));
	ParsedResourceTarget bad_bound;
	EXPECT_TRUE(!Parse(env, L"$poolfoo[$a:$missing]", true, &bad_bound, true));
}

static void TestSlotExpressionsAndFilters()
{
	RecordingParseEnvironment env;
	env.filters[L"filterone"];

	ParsedResourceTarget indexed;
	EXPECT_TRUE(Parse(env, L"ps-t[$i]", true, &indexed));
	EXPECT_TRUE(indexed.spec.type == ResourceCopyTargetType::SHADER_RESOURCE);
	EXPECT_TRUE(indexed.slot_expression != nullptr);
	EXPECT_EQ(indexed.spec.max_slot, 128u);

	ParsedResourceTarget filtered;
	EXPECT_TRUE(Parse(env, L"vs-t[filterone]", false, &filtered));
	EXPECT_TRUE(filtered.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_FILTER);
	EXPECT_TRUE(filtered.slot_filter == &env.filters[L"filterone"]);
	EXPECT_TRUE(!filtered.slot_expression);

	ParsedResourceTarget bad_stage_uav;
	EXPECT_TRUE(!Parse(env, L"vs-u[$i]", true, &bad_stage_uav));
}

static void TestSlotFilterIsNoPlainSource()
{
	RecordingParseEnvironment env;
	env.filters[L"filterone"];

	for (const wchar_t *text : { L"ps-t[filterone]", L"ps-t[filterone]->width", L"vb[filterone]" }) {
		env.warnings.clear();

		ParsedResourceTarget source;
		EXPECT_TRUE(!Parse(env, text, true, &source));
		EXPECT_TRUE(source.rejected);
		EXPECT_TRUE(!source.slot_filter);
		EXPECT_EQ(env.warnings.size(), 1u);
		EXPECT_TRUE(env.warnings[0].message.find(L"src-ps-t[filterone]") != std::wstring::npos);
	}

	ParsedResourceTarget game_binding;
	EXPECT_TRUE(Parse(env, L"src-ps-t[filterone]", true, &game_binding));
	EXPECT_TRUE(game_binding.slot_filter == &env.filters[L"filterone"]);
}

static void TestReaderWarningOrder()
{
	RecordingParseEnvironment env;
	const std::wstring input = L"vb2 bogus";
	ArgumentReader args(L"cmd", input, L"Section", &mod_namespace, nullptr, env);
	ParsedResourceTarget first;
	ParsedResourceTarget second;

	EXPECT_TRUE(args.GetParsedTarget(&first, true));
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));
	EXPECT_TRUE(!args.GetParsedTarget(&second, true));
	EXPECT_TRUE(!args.Fail());

	bool traced = false;
	for (const std::wstring &line : env.debug_lines)
		traced |= line == L"  ResourceCopyTarget: 'vb2'\n";
	EXPECT_TRUE(traced);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message.find(L"Unknown target: bogus") != std::wstring::npos);
}

static void TestReaderFilters()
{
	RecordingParseEnvironment env;
	env.filters[L"filterone"];
	const std::wstring input = L"filterone nosuchfilter";
	ArgumentReader args(L"cmd", input, L"Section", &mod_namespace, nullptr, env);
	ParsedFilterTarget filter;

	EXPECT_TRUE(args.GetParsedFilter(&filter, true));
	EXPECT_TRUE(filter.filter == &env.filters[L"filterone"]);
	EXPECT_TRUE(filter.type == ResourceFilterTargetType::FILTER);
	EXPECT_TRUE(args.ConsumeSeparator(SeparatorMode::Space));
	EXPECT_TRUE(!args.GetParsedFilter(&filter, true));
	EXPECT_TRUE(!args.Fail());
	EXPECT_TRUE(env.warnings.back().message.find(L"Unknown filter: nosuchfilter") != std::wstring::npos);
}

int main()
{
	TestPipelineSlots();
	TestPipelineSlotsRejected();
	TestCustomResourceLookupOrder();
	TestResourceMembers();
	TestPools();
	TestPoolLastFrame();
	TestRanges();
	TestPoolVariableRanges();
	TestSlotExpressionsAndFilters();
	TestSlotFilterIsNoPlainSource();
	TestReaderWarningOrder();
	TestReaderFilters();
	return 0;
}
