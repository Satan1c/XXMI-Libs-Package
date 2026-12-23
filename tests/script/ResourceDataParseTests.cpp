#include "Script/Host/IniHost.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/SectionParse.h"
#include "Script/Ini/ResourceDesc.h"
#include "tests/test_support.h"

#include <cstdlib>
#include <cstring>
#include <vector>

using namespace xxmi;

namespace {
IniSections sections;
std::vector<std::wstring> warnings;

void Warn(const std::wstring &message) { warnings.push_back(message); }

void PlainNarrowWarning(const std::string &message) { Warn(std::wstring(message.begin(), message.end())); }

void WarnNarrow(const std::wstring &before, const std::string &value, const std::wstring &after)
{
	Warn(before + std::wstring(value.begin(), value.end()) + after);
}

void SetData(const wchar_t *data)
{
	warnings.clear();
	sections[L"ResourceA"].kv_map[L"data"] = data;
}

template <typename T>
void ExpectData(const CustomResourceDesc &resource, const std::vector<T> &expected)
{
	EXPECT_TRUE(resource.initial_data != nullptr);
	EXPECT_EQ(resource.initial_data_size, expected.size() * sizeof(T));
	EXPECT_EQ(std::memcmp(resource.initial_data, expected.data(), resource.initial_data_size), 0);
}
}

static void ExpectDataRejected(CustomResourceDesc &resource, const std::wstring &warning)
{
	DxgiFormatCode runtime_format = 0;

	SetData(L"\"payload\"");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);

	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_EQ(warnings[0], warning);
	EXPECT_TRUE(resource.initial_data == nullptr);
}

static void TestInitialDataNeedsABufferWithoutAFile()
{
	CustomResourceDesc with_file;
	with_file.override_type = CustomResourceType::BUFFER;
	with_file.filename = L"data.bin";
	ExpectDataRejected(with_file, L"Initial data and filename cannot be used together\n - [ResourceA]\n");

	CustomResourceDesc texture;
	texture.override_type = CustomResourceType::TEXTURE2D;
	ExpectDataRejected(texture, L"Initial data currently only supported on buffers\n - [ResourceA]\n");
}

int main()
{
	host::SetIniHostPolicy({
		.evaluate_expression = nullptr,
		.warn = Warn,
		.log_debug = nullptr,
		.log_int = nullptr,
		.log_bool = nullptr,
		.log_float = nullptr,
		.section_namespace = nullptr,
		.log_info = nullptr,
		.fatal = nullptr,
		.log_narrow_setting = nullptr,
		.warn_narrow_value = WarnNarrow,
	});
	SetIniSettingsSections(sections);

	TestInitialDataNeedsABufferWithoutAFile();

	CustomResourceDesc resource;
	resource.override_type = CustomResourceType::BUFFER;
	DxgiFormatCode runtime_format = 0;

	SetData(L"R32_FLOAT 1.25 0x3f800000 invalid -2");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<float>{1.25f, 1, -2});
	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_EQ(warnings[0], std::wstring(L"String-to-typed-array parse error: invalid\n"));
	EXPECT_EQ(runtime_format, 0);
	free(resource.initial_data);

	resource.override_format = ParseDxgiFormatCode("R16_UINT", false);
	SetData(L"65535 0x01020304");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint16_t>{65535, 0x0304});
	EXPECT_TRUE(warnings.empty());
	free(resource.initial_data);

	SetData(L"R8_SNORM -1.2 -0.5 0.5 1.2");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<int8_t>{-127, -63, 63, 127});
	EXPECT_EQ(warnings.size(), size_t(2));
	free(resource.initial_data);

	SetData(L"R16_UNORM 0 0.5 1 nan");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint16_t>{0, 32767, 65535, 0});
	EXPECT_EQ(warnings.size(), size_t(1));
	free(resource.initial_data);

	resource.override_format = kFormatCodeUnset;
	SetData(L"\"payload\"");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<char>{'p', 'a', 'y', 'l', 'o', 'a', 'd'});
	EXPECT_EQ(runtime_format, ParseDxgiFormatCode("R8_UINT", false));
	EXPECT_EQ(resource.override_format, kFormatCodeUnset);
	EXPECT_TRUE(warnings.empty());
	free(resource.initial_data);
	resource.initial_data = nullptr;
	resource.initial_data_size = 0;

	// One byte per character: U+00E9 keeps its byte, U+0131 does not fit one and becomes '?'.
	SetData(L"\"\u00e9\u0131\"");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<unsigned char>{0xE9, '?'});
	EXPECT_TRUE(warnings.empty());
	free(resource.initial_data);
	resource.initial_data = nullptr;
	resource.initial_data_size = 0;
}
