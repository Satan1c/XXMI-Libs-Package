// Path text helpers: they must not throw or read out of range on any input.
#include "Core/Text.h"
#include "tests/test_support.h"

#include <string>
#include <vector>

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

	// The end of a path starts at a folder boundary, unless the tail brings its own backslash or is the whole path:
	EXPECT_EQ(std::wstring(path_end_for(L"C:\\Games\\Game.exe", L"Game.exe").value_or(L"?")), std::wstring(L"Game.exe"));
	EXPECT_EQ(std::wstring(path_end_for(L"C:\\Games\\Bin\\Game.exe", L"bin\\game.exe").value_or(L"?")), std::wstring(L"Bin\\Game.exe"));
	EXPECT_EQ(std::wstring(path_end_for(L"C:\\Bin\\Game.exe", L"\\Bin\\Game.exe").value_or(L"?")), std::wstring(L"\\Bin\\Game.exe"));
	EXPECT_EQ(std::wstring(path_end_for(L"C:\\Game.exe", L"C:\\Game.exe").value_or(L"?")), std::wstring(L"C:\\Game.exe"));
	EXPECT_FALSE(path_end_for(L"C:\\Games\\MyGame.exe", L"Game.exe").has_value());
	EXPECT_FALSE(path_end_for(L"C:\\Games\\OldBin\\Game.exe", L"Bin\\Game.exe").has_value());
	EXPECT_FALSE(path_end_for(L"Game.exe", L"Bin\\Game.exe").has_value());
	EXPECT_FALSE(path_end_for(L"C:\\Game.exe", L"").has_value());

	// Only the trailing extension is replaced, never a ".bin" in a directory name:
	EXPECT_EQ(replace_extension(L"cache\\1234-vs.bin", L".bin", L".txt").value_or(L"?"), std::wstring(L"cache\\1234-vs.txt"));
	EXPECT_EQ(replace_extension(L"mods.bin\\1234-vs.bin", L".bin", L".txt").value_or(L"?"), std::wstring(L"mods.bin\\1234-vs.txt"));
	EXPECT_FALSE(replace_extension(L"mods.bin\\1234-vs", L".bin", L".txt").has_value());
	EXPECT_FALSE(replace_extension(L"1234-vs.dat", L".bin", L".txt").has_value());
	EXPECT_FALSE(replace_extension(L"", L".bin", L".txt").has_value());

	// An HLSL file conflicts with assembly files and the other way round:
	{
		const std::vector<std::wstring> hlsl = conflicting_shader_paths(L"fixes\\1234-vs_replace.txt");
		EXPECT_EQ(hlsl.size(), static_cast<size_t>(2));
		EXPECT_EQ(hlsl[0], std::wstring(L"fixes\\1234-vs.txt"));
		EXPECT_EQ(hlsl[1], std::wstring(L"fixes\\1234-vs.bin"));

		const std::vector<std::wstring> assembly = conflicting_shader_paths(L"fixes\\1234-vs.txt");
		EXPECT_EQ(assembly.size(), static_cast<size_t>(2));
		EXPECT_EQ(assembly[0], std::wstring(L"fixes\\1234-vs_replace.txt"));
		EXPECT_EQ(assembly[1], std::wstring(L"fixes\\1234-vs_replace.bin"));

		// A dot in a directory name is not the extension, and a path at the buffer limit builds no overflow:
		const std::vector<std::wstring> dotted = conflicting_shader_paths(L"mods.v2\\1234-vs.txt");
		EXPECT_EQ(dotted[0], std::wstring(L"mods.v2\\1234-vs_replace.txt"));
		EXPECT_EQ(conflicting_shader_paths(std::wstring(300, L'a') + L".txt").size(), static_cast<size_t>(2));
		EXPECT_TRUE(conflicting_shader_paths(L"fixes\\1234-vs").empty());
	}

	// Empty names are dropped, whichever separators surround them:
	EXPECT_EQ(split_name_list("A B"), (std::vector<std::string>{ "A", "B" }));
	EXPECT_EQ(split_name_list(" a,b \tc,, d "), (std::vector<std::string>{ "a", "b", "c", "d" }));
	EXPECT_TRUE(split_name_list(", ,").empty());
	EXPECT_TRUE(split_name_list("").empty());

	// One character is kept for the terminator:
	EXPECT_EQ(fits_path_buffer(259, 260), true);
	EXPECT_EQ(fits_path_buffer(260, 260), false);

	return 0;
}
