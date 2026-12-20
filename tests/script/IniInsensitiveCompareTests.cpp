#include "Script/Ini/IniDocument.h"
#include "tests/test_support.h"

#include <cwchar>
#include <map>
#include <string>
#include <vector>

#ifndef _WIN32
#include <strings.h>
#endif

using namespace xxmi;

namespace {

int ReferenceCompare(const std::wstring &x, const std::wstring &y)
{
#ifdef _WIN32
	return _wcsicmp(x.c_str(), y.c_str());
#else
	return wcscasecmp(x.c_str(), y.c_str());
#endif
}

const std::vector<std::wstring> samples = {
	L"", L"a", L"A", L"ab", L"AB", L"aB", L"abc", L"b", L"B", L"Key1", L"KEY1", L"key10", L"key2",
	L"TextureOverrideA", L"textureoverridea", L"TextureOverride", L"Z", L"z1", L"_x", L"[x]",
};

void TestLessKeepsTheCompareOrder()
{
	const WStringInsensitiveLess less;
	const WStringInsensitiveEquality equal;

	for (const std::wstring &x : samples) {
		for (const std::wstring &y : samples) {
			const int expected = ReferenceCompare(x, y);

			EXPECT_EQ(less(x, y), expected < 0);
			EXPECT_EQ(equal(x, y), expected == 0);
		}
	}
}

void TestViewsStopAtTheirEnd()
{
	const WStringInsensitiveLess less;
	const std::wstring text = L"abcdef";

	EXPECT_TRUE(less(std::wstring_view(text).substr(0, 3), std::wstring_view(text).substr(0, 4)));
	EXPECT_FALSE(less(std::wstring_view(text).substr(0, 3), L"ABC"));
	EXPECT_FALSE(less(L"ABC", std::wstring_view(text).substr(0, 3)));
}

void TestSectionsSortAndDeduplicateByCase()
{
	std::map<std::wstring, int, WStringInsensitiveLess> sections;

	for (const std::wstring &name : samples)
		sections[name]++;

	EXPECT_EQ(sections.at(L"KEY1"), 2);
	EXPECT_EQ(sections.at(L"textureoverridea"), 2);
	EXPECT_EQ(sections.begin()->first, std::wstring());
	EXPECT_EQ(sections.size(), size_t(14));
}

}

int main()
{
	TestLessKeepsTheCompareOrder();
	TestViewsStopAtTheirEnd();
	TestSectionsSortAndDeduplicateByCase();
	return 0;
}
