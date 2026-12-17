#include "../../Core/Variables/VariableStorage.h"
#include "../../Script/Ini/DxgiFormatNames.h"
#include "tests/test_support.h"

#include <cstring>

using namespace xxmi;

static void TestFormatNames()
{
	EXPECT_EQ(std::strcmp(DxgiFormatName(2), "R32G32B32A32_FLOAT"), 0);
	EXPECT_EQ(std::strcmp(DxgiFormatName(28), "R8G8B8A8_UNORM"), 0);
	EXPECT_EQ(std::strcmp(DxgiFormatName(98), "BC7_UNORM"), 0);
	EXPECT_EQ(std::strcmp(DxgiFormatName(100000), "UNKNOWN"), 0);
}

static void TestParseByName()
{
	EXPECT_EQ(ParseDxgiFormatCode("R8G8B8A8_UNORM", false), 28);
	EXPECT_EQ(ParseDxgiFormatCode("r8g8b8a8_unorm", false), 28);
	EXPECT_EQ(ParseDxgiFormatCode("DXGI_FORMAT_R8G8B8A8_UNORM", false), 28);
	EXPECT_EQ(ParseDxgiFormatCode("dxgi_format_bc7_unorm", false), 98);
	EXPECT_EQ(ParseDxgiFormatCode(L"R32G32B32A32_FLOAT", false), 2);
	EXPECT_EQ(ParseDxgiFormatCode("UNKNOWN", false), 0);
}

static void TestParseRejects()
{
	EXPECT_EQ(ParseDxgiFormatCode("NOT_A_FORMAT", false), kDxgiFormatInvalid);
	EXPECT_EQ(ParseDxgiFormatCode("R8G8B8A8_UNORM_EXTRA", false), kDxgiFormatInvalid);
	EXPECT_EQ(ParseDxgiFormatCode("", false), kDxgiFormatInvalid);
	EXPECT_EQ(ParseDxgiFormatCode(L"R8G8\u00e9", false), kDxgiFormatInvalid);
}

static void TestParseNumeric()
{
	EXPECT_EQ(ParseDxgiFormatCode("28", true), 28);
	EXPECT_EQ(ParseDxgiFormatCode(L"98", true), 98);
	EXPECT_EQ(ParseDxgiFormatCode("28", false), kDxgiFormatInvalid);
	EXPECT_EQ(ParseDxgiFormatCode("28x", true), kDxgiFormatInvalid);
}

static void TestRegisterUnknownSetting()
{
	unknown_variables.clear();
	RegisterUnknownSetting(L"$mystery", 2.5f);
	RegisterUnknownSetting(L"$mystery", 3.5f);
	EXPECT_EQ(unknown_variables.size(), 1u);
	EXPECT_EQ(unknown_variables.at(L"$mystery"), 3.5f);
}

int main()
{
	TestFormatNames();
	TestParseByName();
	TestParseRejects();
	TestParseNumeric();
	TestRegisterUnknownSetting();
	return 0;
}
