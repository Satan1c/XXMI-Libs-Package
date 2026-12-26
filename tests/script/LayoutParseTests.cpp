#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Ini/ResourceDesc.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

ParsedResourceTarget Target(RecordingParseEnvironment &env, const std::wstring &text)
{
	ParsedResourceTarget target;
	EXPECT_TRUE(ParseResourceTarget(text.c_str(), false, &ini_namespace, nullptr, true, true, env, &target));

	return target;
}

bool Layout(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst,
		const std::wstring &value)
{
	return ParseLayoutElementOperation(section, &ini_namespace, Target(env, dst), value, env, factory) != nullptr;
}

}

static void TestFormatOverride()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	EXPECT_TRUE(Layout(env, factory, L"vb1->elementformat(blendindices, 0)", L"R16G16B16A16_FLOAT"));
	EXPECT_EQ(factory.layout_elements.size(), 1u);
	EXPECT_TRUE(factory.layout_elements[0].semantic_name == "BLENDINDICES");
	EXPECT_EQ(factory.layout_elements[0].input_slot, 1u);
	EXPECT_EQ(factory.layout_elements[0].format, ParseDxgiFormatCode(L"R16G16B16A16_FLOAT", false));
	EXPECT_EQ(factory.layout_elements[0].aligned_byte_offset, kLayoutValueUnchanged);
	EXPECT_TRUE(factory.layout_elements[0].dst.member_args[1].expression != nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnknownFormatWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	EXPECT_TRUE(!Layout(env, factory, L"vb0->elementformat(position, 0)", L"NOT_A_FORMAT"));
	EXPECT_TRUE(factory.layout_elements.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Unknown format \"NOT_A_FORMAT\"\n - [CommandListTest] @ [mod]\n");
}

static void TestOffsetOverride()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	EXPECT_TRUE(Layout(env, factory, L"vb0->elementoffset(texcoord, 1)", L"12"));
	EXPECT_EQ(factory.layout_elements.size(), 1u);
	EXPECT_EQ(factory.layout_elements[0].aligned_byte_offset, 12u);
	EXPECT_EQ(factory.layout_elements[0].format, 0);

	EXPECT_TRUE(!Layout(env, factory, L"vb0->elementoffset(texcoord, 1)", L"twelve"));
	EXPECT_EQ(factory.layout_elements.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestOffsetOutOfRangeWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	for (const wchar_t *offset : { L"-4", L"-1", L"nan", L"inf", L"4294967296" })
		EXPECT_TRUE(!Layout(env, factory, L"vb0->elementoffset(texcoord, 1)", offset));

	EXPECT_TRUE(factory.layout_elements.empty());
	EXPECT_EQ(env.warnings.size(), 5u);
	EXPECT_TRUE(env.warnings[0].message
			== L"ElementOffset needs a byte offset of 0 or more: \"-4\"\n - [CommandListTest] @ [mod]\n");
}

static void TestSemanticNameValidation()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	EXPECT_TRUE(!Layout(env, factory, L"vb0->elementformat(pos-ition, 0)", L"R32_FLOAT"));
	EXPECT_TRUE(factory.layout_elements.empty());
	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(Layout(env, factory, L"vb0->elementformat(" + std::wstring(256, L'a') + L", 0)", L"R32_FLOAT"));
	EXPECT_TRUE(!Layout(env, factory, L"vb0->elementformat(" + std::wstring(257, L'a') + L", 0)", L"R32_FLOAT"));
	EXPECT_EQ(factory.layout_elements.size(), 1u);
}

static void TestOnlyPlainVertexBufferMembers()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;

	EXPECT_TRUE(ParseLayoutElementOperation(section, &ini_namespace, Target(env, L"vb0"), L"R32_FLOAT", env, factory) == nullptr);
	EXPECT_TRUE(ParseLayoutElementOperation(section, &ini_namespace, Target(env, L"vb[$i]->elementformat(position, 0)"),
			L"R32_FLOAT", env, factory) == nullptr);
	EXPECT_TRUE(factory.layout_elements.empty());
	EXPECT_TRUE(env.warnings.empty());
}

int main()
{
	TestFormatOverride();
	TestUnknownFormatWarns();
	TestOffsetOverride();
	TestOffsetOutOfRangeWarns();
	TestSemanticNameValidation();
	TestOnlyPlainVertexBufferMembers();
	return 0;
}
