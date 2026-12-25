// narrow_low_bytes against the std::string(begin, end) loop it replaces.
#include "Core/Text.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static std::string ReferenceNarrow(const std::wstring &text)
{
	std::string out;
	for (const wchar_t c : text)
		out.push_back(static_cast<char>(c));
	return out;
}

static void TestLocaleNarrowIsTerminatedWhenLong()
{
	// A long value must come back whole instead of cut at a fixed buffer size:
	const std::wstring long_text(500, L'a');
	EXPECT_EQ(locale_narrow(long_text.c_str()), std::string(500, 'a'));
	EXPECT_EQ(locale_narrow(L""), std::string());
}

static void TestLocaleNarrowKeepsAnAsciiPath()
{
	const std::wstring path = L"C:\\Mods\\probe.hlsl";
	const std::string narrowed = locale_narrow(path.c_str());

	EXPECT_EQ(narrowed.size(), path.size());
	EXPECT_EQ(narrowed, std::string("C:\\Mods\\probe.hlsl"));
}

static void TestAsciiPassesThrough()
{
	EXPECT_EQ(narrow_low_bytes(L""), std::string());
	EXPECT_EQ(narrow_low_bytes(L"[Section] key = value"), std::string("[Section] key = value"));
}

static void TestHighCharactersKeepTheLowByte()
{
	EXPECT_EQ(narrow_low_bytes(L"\x00E9"), std::string("\xE9"));
	EXPECT_EQ(narrow_low_bytes(L"\x0141"), std::string("A"));

	for (unsigned unit = 0; unit <= 0xFFFF; unit++) {
		const std::wstring text(1, static_cast<wchar_t>(unit));
		EXPECT_EQ(narrow_low_bytes(text), ReferenceNarrow(text));
	}
}

static void TestEmbeddedNulIsKept()
{
	const std::wstring text(L"a\0b", 3);
	EXPECT_EQ(narrow_low_bytes(text).size(), static_cast<size_t>(3));
}

int main()
{
	TestAsciiPassesThrough();
	TestLocaleNarrowIsTerminatedWhenLong();
	TestLocaleNarrowKeepsAnAsciiPath();
	TestHighCharactersKeepTheLowByte();
	TestEmbeddedNulIsKept();
	return 0;
}
