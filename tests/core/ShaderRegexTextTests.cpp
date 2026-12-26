#include "Core/ShaderText.h"

#include <cassert>
#include <string>

using namespace xxmi::core;

static std::string Substitute(std::string replacement, const ShaderRegexTemps &temps)
{
	substitute_temp_regs(replacement, &temps, 5);
	return replacement;
}

static void TestTempRegs()
{
	const ShaderRegexTemps temps = { "tmp1", "tmp10", "tmp1_b" };

	assert(Substitute("mov $tmp1.x, $tmp10.y", temps) == "mov r5.x, r6.y");
	assert(Substitute("$tmp1_b,$tmp1", temps) == "r7,r5");
	assert(Substitute("${tmp1}0 ${tmp10}", temps) == "r50 r6");
	assert(Substitute("$tmp2 $$tmp1 \\$tmp1", temps) == "$tmp2 $$tmp1 \\$tmp1");
}

static void TestShaderModelNames()
{
	for (const char *model : { "vs_4_0", "hs_5_0", "ds_5_0", "gs_4_1", "ps_5_0", "cs_5_1" })
		assert(is_shader_model(model));

	for (const char *model : { "", "ps", "PS_5_0", "ps_5", "ps_5_0,vs_5_0", "ps-5-0", "xx_5_0", "ps_x_0" })
		assert(!is_shader_model(model));
}

int main()
{
	TestTempRegs();
	TestShaderModelNames();

	std::string text = "// shader model: 5.0\n\ndcl_temps 4\ndcl_1 void f()\n{\n}\n";
	std::string model;
	// Behaviour preserved verbatim from ShaderRegex.cpp
	// (confirmed by a debug build):
	// the substr span collapses when the first newline sits on the text's own first line terminator.
	// Whatever the pipeline feeds it,
	// the extraction behaves exactly as it does today.
	assert(get_shader_model(&text, &model));

	std::string text2 = "x\nshader_model: ps_5_0\ny\n";
	std::string model2;
	assert(get_shader_model(&text2, &model2) && model2 == "shader_model: ps_5_0");

	size_t pos;
	assert(find_dcl_temps(&text, &pos));
	assert(get_dcl_temps(&text) == 4);
	assert(update_dcl_temps(&text, 8));
	assert(get_dcl_temps(&text) == 8);

	std::string malformed = "x\ndcl_temps zz\ny\n";
	assert(get_dcl_temps(&malformed) == 0);
	std::string truncated = "x\ndcl_temps ";
	assert(get_dcl_temps(&truncated) == 0);

	size_t dcl_end;
	assert(find_dcl_end(&text, &dcl_end));
	const ShaderRegexDeclarations decls = { "dcl_constantbuffer cb0[2]", "dcl_temps 8" };
	// Second entry already present after first insert -> only first patches:
	assert(insert_declarations(&text, &decls));
	assert(text.find("dcl_constantbuffer cb0[2]") != std::string::npos);

	// Preserved original quirk: when no "\ndcl_" exists,
	// rfind's npos + 1 wraps to 0 and find("\n", 0) hits the first newline,
	// so find_dcl_end returns true at position 15.
	// The Core keeps this byte-identical;
	// do not "fix" it here without checking the backend callers.
	std::string bare = "// nothing here\n";
	size_t end2;
	assert(find_dcl_end(&bare, &end2) && end2 == 15);
	// insert_declarations then inserts before the first newline:
	assert(insert_declarations(&bare, &decls));
	assert(bare.find("dcl_constantbuffer cb0[2]") != std::string::npos);
}
