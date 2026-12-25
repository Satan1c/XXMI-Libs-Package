// wide_to_utf8 on both wchar_t widths: ASCII, 2/3/4-byte characters,
// surrogate pairs (16-bit wchar_t only) and lone surrogates.
#include "Common/Utf8.h"
#include "tests/test_support.h"

#include <filesystem>

using namespace xxmi;

namespace {

constexpr bool WIDE_IS_UTF16 = sizeof(wchar_t) == 2;

std::wstring FourByteCharacter()
{
	return WIDE_IS_UTF16 ? std::wstring{static_cast<wchar_t>(0xD83D), static_cast<wchar_t>(0xDE00)} : std::wstring{static_cast<wchar_t>(0x1F600)};
}

std::wstring DecodeUtf8(const std::string &text)
{
	return std::filesystem::path(std::u8string(text.begin(), text.end())).wstring();
}

void TestAscii()
{
	EXPECT_TRUE(wide_to_utf8(L"") == "");
	EXPECT_TRUE(wide_to_utf8(L"d3dx_user.ini") == "d3dx_user.ini");
	EXPECT_TRUE(wide_to_utf8(std::wstring_view(L"a\0b", 3)) == std::string("a\0b", 3));
}

void TestMultiByteCharacters()
{
	EXPECT_TRUE(wide_to_utf8(L"\u00e9") == "\xc3\xa9");
	EXPECT_TRUE(wide_to_utf8(L"\u0131") == "\xc4\xb1");
	EXPECT_TRUE(wide_to_utf8(L"\u20ac") == "\xe2\x82\xac");
}

void TestFourByteCharacter()
{
	const std::wstring pair = FourByteCharacter();

	EXPECT_TRUE(wide_to_utf8(pair) == "\xf0\x9f\x98\x80");
}

void TestDecodeAdvancesPastSurrogatePair()
{
	const std::wstring pair = FourByteCharacter();
	std::size_t index = 0;

	EXPECT_TRUE(utf8_detail::decode_code_point(pair, index) == 0x1F600);
	EXPECT_TRUE(index == pair.size() - 1);
	EXPECT_TRUE(wide_to_utf8(pair + L"a") == "\xf0\x9f\x98\x80" "a");
}

void TestLoneSurrogates()
{
	const std::string replacement = "\xef\xbf\xbd";

	EXPECT_TRUE(wide_to_utf8(std::wstring{wchar_t(0xD800)}) == replacement);
	EXPECT_TRUE(wide_to_utf8(std::wstring{wchar_t(0xDC00)}) == replacement);
	EXPECT_TRUE(wide_to_utf8(std::wstring{wchar_t(0xD83D), L'a'}) == replacement + "a");
	EXPECT_TRUE(wide_to_utf8(std::wstring{wchar_t(0xDE00), wchar_t(0xD83D)}) == replacement + replacement);
}

void TestOutOfRangeCodePoint()
{
	if constexpr (!WIDE_IS_UTF16)
		EXPECT_TRUE(wide_to_utf8(std::wstring{wchar_t(0x110000)}) == "\xef\xbf\xbd");
}

// MigotoIncludeHandler cuts the directory out of the encoded path and decodes it.
void TestPathDirectoryRoundTrips()
{
	const std::wstring chinese = L"\x4E2D\x6587";
	const std::wstring japanese = L"\x65E5\x672C\x8A9E";
	const std::wstring accented = L"\x00E9t\x00E9";

	for (const std::wstring &folder : { chinese, japanese, accented, FourByteCharacter() }) {
		const std::wstring directory = L"C:\\Mods\\" + folder + L"\\";
		const std::string name = wide_to_utf8(directory + L"main.hlsl");
		const std::string encoded_directory = name.substr(0, name.find_last_of("\\/") + 1);

		EXPECT_TRUE(DecodeUtf8(encoded_directory) == directory);
	}
}

}

int main()
{
	TestAscii();
	TestMultiByteCharacters();
	TestFourByteCharacter();
	TestDecodeAdvancesPastSurrogatePair();
	TestLoneSurrogates();
	TestOutOfRangeCodePoint();
	TestPathDirectoryRoundTrips();

	return 0;
}
