// Shader target parsing: the pipeline stage letter and the optional member suffix with its slot argument.
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

bool Parse(RecordingParseEnvironment &env, const std::wstring &text, ParsedShaderTarget *out)
{
	return ParseShaderTarget(text.c_str(), true, &ini_namespace, nullptr, env, out);
}

}

static void TestEveryStageLetterIsAShader()
{
	RecordingParseEnvironment env;

	for (const wchar_t letter : std::wstring(L"vhdgpc")) {
		ParsedShaderTarget target;

		EXPECT_TRUE(Parse(env, std::wstring(1, letter) + L"s", &target));
		EXPECT_TRUE(target.shader_type == letter);
		EXPECT_TRUE(target.evaluation_mode == ShaderTargetEvaluationMode::SHADER);
	}
}

static void TestNotAStageIsRejected()
{
	RecordingParseEnvironment env;

	for (const wchar_t *text : {L"", L"v", L"xs", L"vx", L"vss", L"psx", L"ps ", L"VS"}) {
		ParsedShaderTarget target;

		EXPECT_TRUE(!Parse(env, text, &target));
	}

	ParsedShaderTarget unused;

	EXPECT_TRUE(!ParseShaderTarget(nullptr, true, &ini_namespace, nullptr, env, &unused));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestMemberWithoutArgumentsSetsTheMode()
{
	RecordingParseEnvironment env;
	ParsedShaderTarget target;

	EXPECT_TRUE(Parse(env, L"ps->cb_mask", &target));
	EXPECT_TRUE(target.shader_type == L'p');
	EXPECT_TRUE(target.evaluation_mode == ShaderTargetEvaluationMode::DCL_CB_MASK);
	EXPECT_TRUE(target.member_args[0].type == MemberArgType::None);
}

static void TestMemberTakesASlotArgument()
{
	RecordingParseEnvironment env;
	ParsedShaderTarget target;

	EXPECT_TRUE(Parse(env, L"cs->srv_stride(3)", &target));
	EXPECT_TRUE(target.shader_type == L'c');
	EXPECT_TRUE(target.evaluation_mode == ShaderTargetEvaluationMode::DCL_SRV_STRIDE);
	EXPECT_TRUE(target.member_args[0].type == MemberArgType::Unsigned);
	EXPECT_TRUE(target.member_args[0].expression != nullptr);
}

static void TestEveryMemberNameIsKnown()
{
	RecordingParseEnvironment env;

	for (const wchar_t *text : {L"vs->cb_slot_count", L"vs->cb_first_slot", L"vs->cb_last_slot", L"vs->srv_mask",
			L"vs->srv_slot_count", L"vs->srv_first_slot", L"vs->srv_last_slot"}) {
		ParsedShaderTarget target;

		EXPECT_TRUE(Parse(env, text, &target));
		EXPECT_TRUE(target.evaluation_mode != ShaderTargetEvaluationMode::SHADER);
	}
}

static void TestUnknownMemberLeavesATargetThatIsNotAStage()
{
	RecordingParseEnvironment env;
	ParsedShaderTarget target;

	EXPECT_TRUE(!Parse(env, L"ps->cb_nothing", &target));
	EXPECT_TRUE(target.evaluation_mode == ShaderTargetEvaluationMode::SHADER);
}

int main()
{
	TestEveryStageLetterIsAShader();
	TestNotAStageIsRejected();
	TestMemberWithoutArgumentsSetsTheMode();
	TestMemberTakesASlotArgument();
	TestEveryMemberNameIsKnown();
	TestUnknownMemberLeavesATargetThatIsNotAStage();
	return 0;
}
