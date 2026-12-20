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

	EXPECT_EQ(std::wstring(directory_part(L"C:\\game\\d3d11.dll")), std::wstring(L"C:\\game\\"));
	// No separator: nothing to keep, and no null dereference as with wcsrchr(...)[1]:
	EXPECT_EQ(std::wstring(directory_part(L"d3d11.dll")), std::wstring());
	EXPECT_EQ(std::wstring(directory_part(L"")), std::wstring());

	EXPECT_EQ(std::wstring(trim_trailing_spaces(L"ShaderFixes  ")), std::wstring(L"ShaderFixes"));
	EXPECT_EQ(std::wstring(trim_trailing_spaces(L"   ")), std::wstring());
	EXPECT_EQ(std::wstring(trim_trailing_spaces(L"")), std::wstring());

	EXPECT_EQ(std::wstring(without_extension(L"mod\\a.hlsl")), std::wstring(L"mod\\a"));
	EXPECT_EQ(std::wstring(without_extension(L"mod.v2\\a")), std::wstring(L"mod.v2\\a"));

	// One character is kept for the terminator:
	EXPECT_EQ(fits_path_buffer(259, 260), true);
	EXPECT_EQ(fits_path_buffer(260, 260), false);

	return 0;
}
