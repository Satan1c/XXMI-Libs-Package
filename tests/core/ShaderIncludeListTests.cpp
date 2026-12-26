// The saved list of included files must survive a moved fix, and damaged text must not pass as an empty list.
#include "Core/ShaderIncludeList.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi::core;

int main()
{
	const std::string directory = "C:\\game\\ShaderFixes\\";
	const ShaderIncludeList includes = {
		{ directory + "common.hlsl", 0x0123456789abcdef },
		{ directory + "sub/nested file.hlsl", 0 },
		{ "D:\\shared\\lib.hlsl", 0xffffffffffffffff },
	};
	const std::string text = format_shader_includes(includes, directory);

	EXPECT_EQ(text, std::string(
		"0123456789abcdef r common.hlsl\n"
		"0000000000000000 r sub/nested file.hlsl\n"
		"ffffffffffffffff u D:\\shared\\lib.hlsl\n"));
	EXPECT_TRUE(parse_shader_includes(text, directory) == includes);

	// The files next to the shader follow it to another directory, the others stay where they are:
	const auto moved = parse_shader_includes(text, "E:\\other\\");
	EXPECT_TRUE(moved.has_value());
	EXPECT_EQ(moved->size(), static_cast<size_t>(3));
	EXPECT_EQ((*moved)[0].path, std::string("E:\\other\\common.hlsl"));
	EXPECT_EQ((*moved)[2].path, std::string("D:\\shared\\lib.hlsl"));

	// A shader in the working directory has no directory part:
	const ShaderIncludeList local = { { "common.hlsl", 1 } };
	EXPECT_TRUE(parse_shader_includes(format_shader_includes(local, ""), "") == local);

	EXPECT_EQ(format_shader_includes({}, directory), std::string());
	EXPECT_TRUE(parse_shader_includes("", directory) == ShaderIncludeList());

	// Damaged text: cut short, a bad hash, an unknown kind of path, no path.
	EXPECT_FALSE(parse_shader_includes(text.substr(0, text.size() - 1), directory).has_value());
	EXPECT_FALSE(parse_shader_includes("0123456789abcdeg r common.hlsl\n", directory).has_value());
	EXPECT_FALSE(parse_shader_includes("0123456789abcdef x common.hlsl\n", directory).has_value());
	EXPECT_FALSE(parse_shader_includes("0123456789abcdef r \n", directory).has_value());
	EXPECT_FALSE(parse_shader_includes("\n", directory).has_value());

	EXPECT_TRUE(mentions_include("#include \"common.hlsl\"\n"));
	EXPECT_TRUE(mentions_include("#define A 1\n\t# \tinclude <common.hlsl>\n"));
	EXPECT_FALSE(mentions_include("#define include_count 1\n// include\n#"));
	EXPECT_FALSE(mentions_include(""));

	return 0;
}
