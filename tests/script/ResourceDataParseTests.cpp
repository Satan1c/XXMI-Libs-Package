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
	EXPECT_EQ(resource.initial_data->size(), expected.size() * sizeof(T));
	EXPECT_EQ(std::memcmp(resource.initial_data->data(), expected.data(), resource.initial_data->size()), 0);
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

static void ExpectInlineFormatUnused(CustomResourceDesc resource)
{
	DxgiFormatCode runtime_format = 0;

	SetData(L"R32_FLOAT 1 2 3");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);

	ExpectData(resource, std::vector<float>{1, 2, 3});
	EXPECT_EQ(runtime_format, 0);
}

static void TestInlineFormatOnlyFormatsATypedBuffer()
{
	CustomResourceDesc structured;
	structured.override_type = CustomResourceType::STRUCTURED_BUFFER;
	ExpectInlineFormatUnused(structured);

	CustomResourceDesc with_stride;
	with_stride.override_type = CustomResourceType::BUFFER;
	with_stride.override_stride = 12;
	ExpectInlineFormatUnused(with_stride);

	CustomResourceDesc with_format;
	with_format.override_type = CustomResourceType::BUFFER;
	with_format.override_format = ParseDxgiFormatCode("R16_UINT", false);
	ExpectInlineFormatUnused(with_format);
}

static void TestHexIsRawBitsInNormalizedFormats()
{
	CustomResourceDesc resource;
	resource.override_type = CustomResourceType::BUFFER;
	DxgiFormatCode runtime_format = 0;

	SetData(L"R8G8B8A8_UNORM 0xff 0x80 1 0.5");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint8_t>{0xff, 0x80, 0xff, 0x7f});

	SetData(L"R8_SNORM 0x81 0x7f -1");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<int8_t>{-127, 127, -127});

	SetData(L"R16_UNORM 0xffff 0x1234 1");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint16_t>{0xffff, 0x1234, 0xffff});

	SetData(L"R16_SNORM 0x8001 0x0000ffff");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<int16_t>{-32767, -1});
	EXPECT_TRUE(warnings.empty());
}

static void TestTooWideHexWarns()
{
	CustomResourceDesc resource;
	resource.override_type = CustomResourceType::BUFFER;
	DxgiFormatCode runtime_format = 0;

	SetData(L"R8_UNORM 0x1ff 0xff");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint8_t>{0xff, 0xff});
	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_EQ(warnings[0], std::wstring(L"Value too wide for the 8-bit channel: 0x1ff\n"));

	SetData(L"R16_SNORM 0x3f800000");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<int16_t>{0});
	EXPECT_EQ(warnings.size(), size_t(1));
}

static void TestHexAbove32BitsWarns()
{
	CustomResourceDesc resource;
	resource.override_type = CustomResourceType::BUFFER;
	DxgiFormatCode runtime_format = 0;

	SetData(L"R8_UNORM 0x100000000 0x1000000ff 0x00000000000000007f");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint8_t>{0, 0xff, 0x7f});
	EXPECT_EQ(warnings.size(), size_t(2));
	EXPECT_EQ(warnings[0], std::wstring(L"Value too wide for the 8-bit channel: 0x100000000\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Value too wide for the 8-bit channel: 0x1000000ff\n"));

	SetData(L"R16_SNORM 0x100001234 0x10000000000000000");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	EXPECT_EQ(warnings.size(), size_t(2));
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
	TestInlineFormatOnlyFormatsATypedBuffer();
	TestHexIsRawBitsInNormalizedFormats();
	TestTooWideHexWarns();
	TestHexAbove32BitsWarns();

	CustomResourceDesc resource;
	resource.override_type = CustomResourceType::BUFFER;
	DxgiFormatCode runtime_format = 0;

	SetData(L"R32_FLOAT 1.25 0x3f800000 invalid -2");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<float>{1.25f, 1, -2});
	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_EQ(warnings[0], std::wstring(L"String-to-typed-array parse error: invalid\n"));
	EXPECT_EQ(runtime_format, ParseDxgiFormatCode("R32_FLOAT", false));
	EXPECT_EQ(resource.override_format, kFormatCodeUnset);

	resource.override_format = ParseDxgiFormatCode("R16_UINT", false);
	SetData(L"65535 0x01020304");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint16_t>{65535, 0x0304});
	EXPECT_TRUE(warnings.empty());

	SetData(L"R8_SNORM -1.2 -0.5 0.5 1.2");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<int8_t>{-127, -63, 63, 127});
	EXPECT_EQ(warnings.size(), size_t(2));

	SetData(L"R16_UNORM 0 0.5 1 nan");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<uint16_t>{0, 32767, 65535, 0});
	EXPECT_EQ(warnings.size(), size_t(1));

	resource.override_format = kFormatCodeUnset;
	SetData(L"\"payload\"");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<char>{'p', 'a', 'y', 'l', 'o', 'a', 'd'});
	EXPECT_EQ(runtime_format, ParseDxgiFormatCode("R8_UINT", false));
	EXPECT_EQ(resource.override_format, kFormatCodeUnset);
	EXPECT_TRUE(warnings.empty());

	// A pool element's desc is a copy of the template's: both see the same bytes and neither owns them alone.
	const CustomResourceDesc element = resource;
	EXPECT_TRUE(element.initial_data == resource.initial_data);
	EXPECT_EQ(resource.initial_data.use_count(), 2);

	// One byte per character: U+00E9 keeps its byte, U+0131 does not fit one and becomes '?'.
	SetData(L"\"\u00e9\u0131\"");
	ParseResourceInitialData(resource, L"ResourceA", runtime_format, PlainNarrowWarning);
	ExpectData(resource, std::vector<unsigned char>{0xE9, '?'});
	EXPECT_TRUE(warnings.empty());
}
