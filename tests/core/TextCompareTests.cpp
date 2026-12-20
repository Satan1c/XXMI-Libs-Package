// StartsWithNoCase and Utf8BomLength against the 1.4.6 rules they replaced.
// 1.4.6 used !_wcsnicmp(text, prefix, wcslen(prefix)) and a three-byte BOM test.
// The ini file readers switch LC_CTYPE to en_US.UTF-8 and restore it.
// Everywhere else the DLL leaves the process default, "C" unless the game changed it.
// Both _wcsnicmp and towlower follow that locale.
// In the "C" locale _wcsnicmp folds only A-Z, which the reference below does.
#include "Core/Text.h"
#include "Script/Ini/IniDocument.h"
#include "tests/test_support.h"

#include <clocale>
#include <cstdint>
#include <cwchar>
#include <string>

using namespace xxmi;

static wchar_t AsciiLower(const wchar_t c)
{
	return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c;
}

// _wcsnicmp(text, prefix, wcslen(prefix)) == 0 in the "C" locale, over NUL-terminated strings.
static bool ReferenceStartsWithNoCase(const std::wstring &text, const std::wstring &prefix)
{
	for (size_t i = 0; i < prefix.size(); i++) {
		const wchar_t t = i < text.size() ? text[i] : L'\0';
		if (AsciiLower(t) != AsciiLower(prefix[i]))
			return false;
	}

	return true;
}

// The 1.4.6 Utf8BomLength, verbatim.
static size_t ReferenceUtf8BomLength(const std::string &bytes)
{
	if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF)
		return 3;
	return 0;
}

static void TestEveryBmpCharacter()
{
	std::setlocale(LC_CTYPE, "C");

	for (uint32_t a = 0; a <= 0xFFFF; a++) {
		const std::wstring text(1, static_cast<wchar_t>(a));

		for (const wchar_t b : {L'a', L'z', L'A', L'Z', L'k', L'\x00C9', L'\x00E9', L'\x0130', L'\x212A'})
			EXPECT_EQ(StartsWithNoCase(text, std::wstring(1, b)), ReferenceStartsWithNoCase(text, std::wstring(1, b)));
	}
}

static void TestPrefixesUsedByTheParsers()
{
	std::setlocale(LC_CTYPE, "C");

	for (const std::wstring prefix : {L"null", L"filter", L"D3D11_PRIMITIVE_TOPOLOGY_", L"no_", L"VK_", L""}) {
		for (const std::wstring text : {L"", L"n", L"NULL", L"Null", L"nul", L"nulL ", L"FILTER", L"filterx", L"Filter1",
				L"d3d11_primitive_topology_trianglelist", L"NO_x", L"vk_a", L"vkx", L"nu\x00DFll"})
			EXPECT_EQ(StartsWithNoCase(text, prefix), ReferenceStartsWithNoCase(text, prefix));
	}

	// A text shorter than the prefix never matches (the NUL terminator differs):
	EXPECT_FALSE(StartsWithNoCase(L"fil", L"filter"));
	EXPECT_TRUE(StartsWithNoCase(L"filter", L"filter"));
	EXPECT_TRUE(StartsWithNoCase(L"anything", L""));
	EXPECT_TRUE(StartsWithNoCase(L"", L""));
}

static void TestNonAsciiStaysUnfoldedInCLocale()
{
	std::setlocale(LC_CTYPE, "C");

	EXPECT_FALSE(StartsWithNoCase(L"\x00C9", L"\x00E9"));
	EXPECT_FALSE(StartsWithNoCase(L"\x212A", L"k"));
}

static void TestUtf8Bom()
{
	const unsigned char interesting[] = {0x00, 0x41, 0xBA, 0xBB, 0xBC, 0xBE, 0xBF, 0xC0, 0xEE, 0xEF, 0xF0, 0xFF};

	for (size_t length = 0; length <= 4; length++) {
		for (const unsigned char a : interesting) {
			for (const unsigned char b : interesting) {
				for (const unsigned char c : interesting) {
					std::string bytes;
					for (const unsigned char byte : {a, b, c, static_cast<unsigned char>(0x20)})
						if (bytes.size() < length)
							bytes.push_back(static_cast<char>(byte));

					EXPECT_EQ(Utf8BomLength(bytes), ReferenceUtf8BomLength(bytes));
				}
			}
		}
	}

	EXPECT_EQ(Utf8BomLength("\xEF\xBB\xBF[Section]"), static_cast<size_t>(3));
	EXPECT_EQ(Utf8BomLength("\xEF\xBB"), static_cast<size_t>(0));
	EXPECT_EQ(Utf8BomLength(""), static_cast<size_t>(0));
}

int main()
{
	TestEveryBmpCharacter();
	TestPrefixesUsedByTheParsers();
	TestNonAsciiStaysUnfoldedInCLocale();
	TestUtf8Bom();
	return 0;
}
