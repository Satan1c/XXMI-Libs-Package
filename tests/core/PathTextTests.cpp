// Path text helpers: they must not throw or read out of range on any input.
#include "Core/Text.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

int main()
{
	EXPECT_EQ(std::wstring(file_extension(L"mod\\tex.dds")), std::wstring(L".dds"));
	EXPECT_EQ(std::wstring(file_extension(L"a.b.png")), std::wstring(L".png"));

	// No dot in the name: this used to throw std::out_of_range from substr(npos).
	EXPECT_EQ(std::wstring(file_extension(L"noextension")), std::wstring());
	EXPECT_EQ(std::wstring(file_extension(L"")), std::wstring());

	// A dot in a directory is not an extension:
	EXPECT_EQ(std::wstring(file_extension(L"mod.v2\\texture")), std::wstring());
	EXPECT_EQ(std::wstring(file_extension(L"mod.v2/texture")), std::wstring());

	return 0;
}
