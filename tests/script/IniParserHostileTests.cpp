// Hostile INI parser corpus: malformed lines, duplicate sections,
// CRLF values that keep the \r (trim set is " \t" only),
// and the "=value" line where the = is at position 0.
// Each quirk is pinned exactly so a future "fix" has to update the test deliberately.
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/IniIncludes.h"
#include "tests/test_support.h"

#include <sstream>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
std::vector<std::wstring> warnings;
std::vector<std::wstring> infos;

// Policy stub: everything is a Settings section, values parse,
// preamble is not a preamble, everything is a key line.
// Mirrors a permissive host.
const IniParsePolicy policy = {
	.namespace_section = [](const std::wstring *, const std::wstring *, std::wstring *) { return false; },
	.is_command_list_section = [](const wchar_t *) { return false; },
	.is_regular_section = [](const wchar_t *s) { return std::wstring_view(s) == L"Settings"; },
	.allow_lines_without_equals = [](const wchar_t *) { return false; },
	.allow_duplicate_key = [](const wchar_t *, const wchar_t *) { return false; },
	.get_deprecated_name = [](const wchar_t *, const wchar_t *, std::wstring *) { return false; },
	.parse_preamble = [](std::wstring *, std::wstring *) { return true; },
	.log_info = [](const std::wstring &message) { infos.push_back(message); },
	.warn = [](const std::wstring &message) { warnings.push_back(message); },
};

// Runs the includes of d3dx.ini, where every recursive include finds `directory_files`.
// mods\a.ini holds `nested`. Returns the files in load order.
std::vector<std::wstring> LoadIncludes(const IniParsePolicy &xxmi_policy, const std::wstring &d3dx,
		const std::vector<std::wstring> &directory_files = {}, const std::wstring &nested = L"")
{
	IniSections includes;
	std::wistringstream root_ini(d3dx);
	ParseIniStream(includes, root_ini, nullptr, xxmi_policy);

	std::vector<std::wstring> loaded;
	ParseIncludedIniFiles(includes,
		[&](const std::wstring &filename) {
			loaded.push_back(filename);
			if (filename != L"mods\\a.ini")
				return;

			std::wistringstream nested_ini(nested);
			ParseIniStream(includes, nested_ini, &filename, xxmi_policy);
		},
		[&](const std::wstring &, const auto &load_file) {
			for (const std::wstring &file : directory_files)
				load_file(file);
		},
		[](const std::wstring &) {}, [](const std::wstring &message) { warnings.push_back(message); });

	return loaded;
}

void TestIncludeKeys(const IniParsePolicy &xxmi_policy)
{
	// Key names ignore case, and repeated include keys are not duplicates.
	warnings.clear();
	auto loaded = LoadIncludes(xxmi_policy,
			L"[Include]\nInclude = mods\\a.ini\ninclude = mods\\b.ini\nInclude_Recursive = mods\n"
			L"User_Config = user.ini\nexclude_recursive = DISABLED*\nexclude_recursive = old*\n",
			{ L"mods\\c.ini" });
	EXPECT_TRUE((loaded == std::vector<std::wstring>{ L"mods\\a.ini", L"mods\\b.ini", L"mods\\c.ini" }));
	EXPECT_TRUE(warnings.empty());

	// These two are only read from d3dx.ini.
	loaded = LoadIncludes(xxmi_policy, L"[Include]\ninclude = mods\\a.ini\n", {},
			L"[Include]\nuser_config = user.ini\nexclude_recursive = DISABLED*\n");
	EXPECT_EQ(loaded.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
	EXPECT_EQ(warnings[0], std::wstring(L"Ignored outside of the [Include] section in d3dx.ini: user_config=user.ini\n - [Include\\mods\\a.ini\\]\n"));
}

void TestRepeatedIncludes(const IniParsePolicy &xxmi_policy)
{
	// The first way to reach a file sets its place in the load order.
	warnings.clear();
	auto loaded = LoadIncludes(xxmi_policy,
			L"[Include]\ninclude = mods\\b.ini\ninclude_recursive = mods\n",
			{ L"mods\\a.ini", L"mods\\B.ini", L"mods\\c.ini" },
			L"[Include]\ninclude = c.ini\ninclude = d.ini\n");
	EXPECT_TRUE((loaded == std::vector<std::wstring>{ L"mods\\b.ini", L"mods\\a.ini", L"mods\\c.ini", L"mods\\d.ini" }));
	EXPECT_TRUE(warnings.empty());

	loaded = LoadIncludes(xxmi_policy,
			L"[Include]\ninclude = mods\\b.ini\ninclude = Mods/b.ini\ninclude = .\\mods\\x\\..\\b.ini\ninclude = ..\\mods\\b.ini\n");
	EXPECT_TRUE((loaded == std::vector<std::wstring>{ L"mods\\b.ini", L"..\\mods\\b.ini" }));
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
}

void TestIniInFolder()
{
	EXPECT_TRUE(IsIniInFolder(L"Mods\\X.ini", L"Mods"));
	EXPECT_TRUE(IsIniInFolder(L"Mods\\a\\X.ini", L"Mods"));

	// Different ways to write the same folder:
	EXPECT_TRUE(IsIniInFolder(L"mods\\X.ini", L"Mods"));
	EXPECT_TRUE(IsIniInFolder(L"Mods/X.ini", L"Mods"));
	EXPECT_TRUE(IsIniInFolder(L"Mods\\X.ini", L"mods/"));
	EXPECT_TRUE(IsIniInFolder(L"Mods\\X.ini", L"Mods\\"));
	EXPECT_TRUE(IsIniInFolder(L"Mods\\X.ini", L".\\Mods"));
	EXPECT_TRUE(IsIniInFolder(L".\\Mods\\X.ini", L"Mods"));
	EXPECT_TRUE(IsIniInFolder(L"Other\\..\\Mods\\X.ini", L"Mods"));
	EXPECT_TRUE(IsIniInFolder(L"X.ini", L"."));

	EXPECT_FALSE(IsIniInFolder(L"ModsOld\\X.ini", L"Mods"));
	EXPECT_FALSE(IsIniInFolder(L"Mods.ini", L"Mods"));
	EXPECT_FALSE(IsIniInFolder(L"Other\\Mods\\X.ini", L"Mods"));
	EXPECT_FALSE(IsIniInFolder(L"Mods\\X.ini", L"Mods\\a"));

	// d3dx.ini has an empty path:
	EXPECT_FALSE(IsIniInFolder(L"", L"Mods"));
	EXPECT_FALSE(IsIniInFolder(L"", L"."));
}

void TestIncludedKeyWarnings(const IniParsePolicy &xxmi_policy)
{
	IniSections sections;
	const std::wstring source = L"mods\\a.ini";
	std::wistringstream d3dx(L"[Logging]\ncalls = 1\n");
	std::wistringstream included(L"[Logging]\nDebug = 1\nlog_level = info\n");
	ParseIniStream(sections, d3dx, nullptr, xxmi_policy);
	ParseIniStream(sections, included, &source, xxmi_policy);

	warnings.clear();
	const auto warn = [](const std::wstring &message) { warnings.push_back(message); };
	WarnOfIncludedKeys(sections, L"Logging", { L"calls", L"debug" }, warn);
	WarnOfIncludedKeys(sections, L"System", { L"calls" }, warn);

	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings[0], std::wstring(L"Ignored in an included file, it only works in d3dx.ini: Debug = 1\n - [Logging] @ [mods\\a.ini]\n"));
}

IniSections ParseDeprecated(const IniParsePolicy &xxmi_policy, const std::wstring &ini, const std::wstring *source = nullptr)
{
	warnings.clear();
	infos.clear();

	IniSections sections;
	std::wistringstream stream(ini);
	ParseIniStream(sections, stream, source, xxmi_policy);

	return sections;
}

void TestDeprecatedSections(const IniParsePolicy &xxmi_policy)
{
	// Nothing inside is checked: not a missing value, a line without =, a repeated key or a repeated section.
	const std::wstring ini =
		L"[Stereo]\nautomatic_mode = 0\nautomatic_mode = 1\nempty =\nnovalue\n"
		L"[profile]\nComment = 3DMigoto\n"
		L"[ConvergenceMap]\n"
		L"[Stereo]\n"
		L"[Hunting]\nhunting = 1\n";
	auto sections = ParseDeprecated(xxmi_policy, ini);

	EXPECT_TRUE(warnings.empty());
	EXPECT_EQ(sections.size(), static_cast<size_t>(1));
	EXPECT_EQ(sections.at(L"Hunting").kv_vec.size(), static_cast<size_t>(1));
	EXPECT_TRUE((infos == std::vector<std::wstring>{
			L"Ignored deprecated lines: [ConvergenceMap], [Profile], [Stereo] @ []\n" }));

	// A mod file, where other sections get a namespace:
	const std::wstring source = L"mods\\a.ini";
	sections = ParseDeprecated(xxmi_policy, ini, &source);

	EXPECT_TRUE(warnings.empty());
	EXPECT_EQ(sections.size(), static_cast<size_t>(1));
	EXPECT_TRUE((infos == std::vector<std::wstring>{
			L"Ignored deprecated lines: [ConvergenceMap], [Profile], [Stereo] @ [mods\\a.ini]\n" }));

	// Misspelt or longer names are not deprecated:
	ParseDeprecated(xxmi_policy, L"[Stero]\n[ProfileOther]\n", &source);
	EXPECT_TRUE((warnings == std::vector<std::wstring>{
			L"Unknown section type\n - [Stero] @ [mods\\a.ini]\n",
			L"Unknown section type\n - [ProfileOther] @ [mods\\a.ini]\n" }));
	EXPECT_TRUE(infos.empty());
}

void TestDeprecatedKeys(const IniParsePolicy &xxmi_policy)
{
	const std::wstring source = L"mods\\a.ini";
	const auto sections = ParseDeprecated(xxmi_policy,
			L"[Rendering]\nFix_SV_Position = 1\nfix_InvTransform =\nfix_InvTransform = a\ncache_shaders = 1\n"
			L"[TextureOverrideA]\nhash = 1\nif $a\n\tpost separation = 0\n\tdraw = 3, 0\nendif\nStereoMode = 2\n"
			L"[TextureOverrideB]\nStereoMode = 1\n"
			L"[KeyA]\nkey = a\nconvergence = 1\n", &source);

	EXPECT_TRUE(warnings.empty());
	EXPECT_TRUE((infos == std::vector<std::wstring>{
			L"Ignored deprecated lines: [Key] convergence, [Rendering] fix_InvTransform, [Rendering] fix_sv_position, "
			L"[TextureOverride] StereoMode, [command list] separation @ [mods\\a.ini]\n" }));

	// The lines around them stay:
	EXPECT_EQ(sections.at(L"Rendering").kv_map.size(), static_cast<size_t>(1));
	const IniSectionVector &commands = sections.at(L"TextureOverride\\mods\\a.ini\\A").kv_vec;
	EXPECT_EQ(commands.size(), static_cast<size_t>(4));
	EXPECT_EQ(commands[2].first, std::wstring(L"draw"));
	EXPECT_EQ(sections.at(L"Key\\mods\\a.ini\\A").kv_vec.size(), static_cast<size_t>(1));

	// The names count only as a key of their own section:
	std::wstring name;
	EXPECT_FALSE(get_deprecated_name(L"Input", L"input", &name));
	EXPECT_FALSE(get_deprecated_name(L"CommandListA", L"StereoMode", &name));
	EXPECT_FALSE(get_deprecated_name(L"CommandListA", L"separations", &name));
	EXPECT_FALSE(get_deprecated_name(L"CommandListA", L"$separation", &name));
	EXPECT_FALSE(get_deprecated_name(L"Rendering", nullptr, &name));
}
}

int main()
{
	// One stream, exact warning order asserted:
	warnings.clear();
	IniSections sections;
	std::wistringstream s(
		L"; leading comment\n"
		L"   [Settings]   \n"
		L"   key   =   value   \n"
		L"key = second\n"
		L"[unclosed\n"
		L"novalue\n"
		L"empty =\n"
		L"[Settings]\n");
	ParseIniStream(sections, s, nullptr, policy);

	EXPECT_EQ(warnings.size(), static_cast<size_t>(5));
	EXPECT_EQ(warnings[0], std::wstring(L"Duplicate key found: key\n - [Settings] @ []\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Unknown section type\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[2], std::wstring(L"Malformed line: \"novalue\"\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[3], std::wstring(L"No value found for: \"empty =\"\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[4], std::wstring(L"Duplicate section found\n - [Settings]\n"));

	EXPECT_EQ(sections.size(), static_cast<size_t>(2));
	const auto &sec = sections.at(L"settings");
	EXPECT_EQ(sec.kv_map.size(), static_cast<size_t>(1));
	EXPECT_EQ(sec.kv_map.at(L"key"), std::wstring(L"value")); // first definition wins
	EXPECT_EQ(sec.kv_vec.size(), static_cast<size_t>(2)); // dup-key line and no-= line skipped
	EXPECT_EQ(sections.count(L"unclosed"), static_cast<size_t>(1)); // section created before type warning
	EXPECT_TRUE(sections.at(L"unclosed").kv_map.empty());

	// CRLF: the value keeps the trailing \r.
	// The trim set at IniParser.cpp is " \t" only,
	// so a CRLF file's values carry the carriage return through to callers.
	// Pin the latent behaviour:
	warnings.clear();
	IniSections crlf;
	std::wistringstream cs(L"[Settings]\r\nkey = value\r\n");
	ParseIniStream(crlf, cs, nullptr, policy);
	const auto &ckv = crlf.at(L"settings").kv_map;
	EXPECT_EQ(ckv.at(L"key"), std::wstring(L"value\r"));

	// Duplicate-section path clears the section;
	// the next key line then reports "Entry outside of section":
	warnings.clear();
	IniSections dup;
	std::wistringstream ds(L"[Settings]\nkey = v\n[Settings]\nkey2 = v2\n");
	ParseIniStream(dup, ds, nullptr, policy);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
	EXPECT_EQ(warnings[0], std::wstring(L"Duplicate section found\n - [Settings]\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Entry outside of section: key2 = v2\n - []\n"));

	// A whitespace-only line between sections is skipped silently:
	warnings.clear();
	IniSections ws;
	std::wistringstream wss(L"[Settings]\n   \nkey = v\n");
	ParseIniStream(ws, wss, nullptr, policy);
	EXPECT_TRUE(warnings.empty());

	// "=value": the = sits at position 0, so find_last_not_of(" \t",
	// SIZE_MAX) returns npos and the whole line becomes the key.
	// The value is still split off. Pin the exact storage:
	warnings.clear();
	IniSections eq;
	std::wistringstream es(L"[Settings]\n=value\n");
	ParseIniStream(eq, es, nullptr, policy);
	const auto &eqkv = eq.at(L"settings").kv_map;
	EXPECT_EQ(eqkv.size(), static_cast<size_t>(1));
	EXPECT_EQ(eqkv.begin()->first, std::wstring(L"=value"));
	EXPECT_EQ(eqkv.begin()->second, std::wstring(L"value"));

	// A bare "[" with no closing bracket previously threw std::out_of_range from substr(npos,
	// ...) (first == npos, last < first).
	// It must now be diagnosed like any other malformed line,
	// not abort the parse.
	// Pin the warning text and that a following valid section still parses:
	warnings.clear();
	IniSections bare;
	std::wistringstream bs(L"[\nkey = v\n[Settings]\nkey = v\n");
	ParseIniStream(bare, bs, nullptr, policy);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[\"\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Entry outside of section: key = v\n - []\n"));

	warnings.clear();
	IniSections bare2;
	std::wistringstream bs2(L"[   \n[Settings]\nkey = v\n");
	ParseIniStream(bare2, bs2, nullptr, policy);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	// The stream-level trim removes the trailing spaces,
	// so the reported line is "[" either way:
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[\"\n"));

	// "[]" also lands in the empty-name branch: the name is genuinely empty,
	// and creating a section called "" would be worse than diagnosing it:
	warnings.clear();
	IniSections empty_name;
	std::wistringstream es2(L"[]\n");
	ParseIniStream(empty_name, es2, nullptr, policy);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[]\"\n"));
	EXPECT_TRUE(empty_name.empty());

	// Exercise the actual shared XXMI rules (not just the permissive test policy).
	IniParsePolicy xxmi_policy = policy;
	xxmi_policy.namespace_section = get_namespaced_section_name;
	xxmi_policy.is_command_list_section = IsCommandListSection;
	xxmi_policy.is_regular_section = IsRegularSection;
	xxmi_policy.allow_lines_without_equals = DoesSectionAllowLinesWithoutEquals;
	xxmi_policy.allow_duplicate_key = whitelisted_duplicate_key;
	xxmi_policy.get_deprecated_name = get_deprecated_name;

	warnings.clear();
	IniSections xxmi_sections;
	const std::wstring source = L"mods\\test.ini";
	std::wistringstream xs(
		L"[TextureOverrideExample]\n"
		L"run = a\n"
		L"run = b\n"
		L"endif\n"
		L"[KeyExample]\n"
		L"key = a\n"
		L"key = b\n"
		L"[ResourceExample]\n"
		L"filename = a\n"
		L"filename = b\n"
		L"[Present]\n"
		L"run = c\n"
		L"[NotASection]\n");
	ParseIniStream(xxmi_sections, xs, &source, xxmi_policy);
	const std::wstring texture_name = L"TextureOverride\\mods\\test.ini\\Example";
	EXPECT_EQ(xxmi_sections.at(texture_name).kv_vec.size(), static_cast<size_t>(3));
	EXPECT_EQ(xxmi_sections.at(L"Key\\mods\\test.ini\\Example").kv_vec.size(), static_cast<size_t>(2));
	EXPECT_EQ(xxmi_sections.at(L"Present").kv_map.at(L"run"), std::wstring(L"c"));
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
	EXPECT_EQ(warnings[0], std::wstring(L"Duplicate key found: filename\n - [Resource\\mods\\test.ini\\Example] @ [mods\\test.ini]\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Unknown section type\n - [NotASection] @ [mods\\test.ini]\n"));
	EXPECT_EQ(std::wstring(SectionPrefix(L"shaderregexTest")), std::wstring(L"ShaderRegex"));
	EXPECT_TRUE(SectionPrefix(L"Present") == nullptr);
	EXPECT_TRUE(DoesSectionAllowLinesWithoutEquals(L"ShaderRegexTest"));
	EXPECT_TRUE(!DoesSectionAllowLinesWithoutEquals(L"Profile"));
	EXPECT_TRUE(IsRegularSection(L"Loader"));
	EXPECT_TRUE(!IsRegularSection(L"LoaderOther"));
	for (const wchar_t *unused : { L"Profile", L"Stereo", L"ConvergenceMap" })
		EXPECT_TRUE(!IsRegularSection(unused));

	const std::wstring key_prefix = L"Key";
	EXPECT_EQ(prefix_upper_bound(xxmi_sections, key_prefix)->first, std::wstring(L"NotASection"));
	std::wstring directory;
	EXPECT_TRUE(get_namespaced_section_path(&xxmi_sections, texture_name.c_str(), &directory));
	EXPECT_EQ(directory, std::wstring(L"mods\\"));
	EXPECT_EQ(get_section_namespace_endpos(xxmi_sections, texture_name.c_str()), texture_name.size() - 7);

	warnings.clear();
	xxmi_policy.parse_preamble = [](std::wstring *line, std::wstring *ini_namespace) {
		return ParseIniPreamble(line, ini_namespace,
			[](std::wstring *value, const std::wstring *) { return *value == L"true"; },
			[](const std::wstring &) {}, [](const std::wstring &message) { warnings.push_back(message); });
	};
	IniSections renamed;
	std::wistringstream rs(L"namespace = custom\ncondition = true\n[ResourceA]\nfilename = test.dds\n");
	ParseIniStream(renamed, rs, &source, xxmi_policy);
	EXPECT_TRUE(warnings.empty());
	const auto &renamed_section = renamed.at(L"Resource\\custom\\A");
	EXPECT_EQ(renamed_section.ini_namespace, std::wstring(L"custom"));
	EXPECT_EQ(renamed_section.ini_path, source);
	EXPECT_TRUE(get_namespaced_section_path(&renamed, L"Resource\\custom\\A", &directory));
	EXPECT_EQ(directory, std::wstring(L"mods\\"));

	IniSections skipped;
	std::wistringstream ss(L"condition = false\n[ResourceA]\nfilename = test.dds\n");
	ParseIniStream(skipped, ss, &source, xxmi_policy);
	EXPECT_TRUE(skipped.empty());

	// Includes are consumed iteratively,
	// with namespace-relative paths and duplicate suppression across passes.
	warnings.clear();
	IniSections includes;
	std::wistringstream root_ini(L"[Include]\ninclude = mods\\a.ini\ninclude_recursive = folders\n");
	ParseIniStream(includes, root_ini, nullptr, xxmi_policy);
	std::vector<std::wstring> loaded;
	ParseIncludedIniFiles(includes,
		[&](const std::wstring &filename) {
			loaded.push_back(filename);
			if (filename == L"mods\\a.ini") {
				std::wistringstream nested(L"[Include]\ninclude = b.ini\ninclude = b.ini\n[ResourceA]\nfilename = data.dds\n");
				ParseIniStream(includes, nested, &filename, xxmi_policy);
			}
		},
		[&](const std::wstring &directory, const auto &) { loaded.push_back(directory); },
		[](const std::wstring &) {}, [](const std::wstring &message) { warnings.push_back(message); });
	EXPECT_EQ(loaded.size(), static_cast<size_t>(3));
	EXPECT_EQ(loaded[0], std::wstring(L"mods\\a.ini"));
	EXPECT_EQ(loaded[1], std::wstring(L"folders"));
	EXPECT_EQ(loaded[2], std::wstring(L"mods\\b.ini"));
	EXPECT_EQ(includes.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings.back(), std::wstring(L"File included multiple times: mods\\b.ini\n - [Include\\mods\\a.ini\\]\n"));

	// Files sort before directories, with case-insensitive order within each group.
	loaded.clear();
	WalkIncludedIniFiles(L"mods",
		[](const std::wstring &path, IniDirectoryEntries &entries) {
			if (path == L"mods") {
				EXPECT_TRUE(entries.AddEntry(L"b.ini", false));
				EXPECT_TRUE(entries.AddEntry(L"A.ini", false));
				EXPECT_TRUE(entries.AddEntry(L"c", true));
				EXPECT_TRUE(entries.AddEntry(L"B", true));
				EXPECT_TRUE(entries.AddEntry(L".", true));
				EXPECT_TRUE(entries.AddEntry(L"..", true));
				EXPECT_FALSE(entries.AddEntry(L"n", false));
				EXPECT_FALSE(entries.AddEntry(L"upper.INI", false));
			} else {
				EXPECT_TRUE(entries.AddEntry(L"nested.ini", false));
			}
			return true;
		}, [&](const std::wstring &file) { loaded.push_back(file); });
	EXPECT_EQ(loaded.size(), static_cast<size_t>(4));
	EXPECT_EQ(loaded[0], std::wstring(L"mods\\A.ini"));
	EXPECT_EQ(loaded[1], std::wstring(L"mods\\b.ini"));
	EXPECT_EQ(loaded[2], std::wstring(L"mods\\B\\nested.ini"));
	EXPECT_EQ(loaded[3], std::wstring(L"mods\\c\\nested.ini"));

	TestIncludeKeys(xxmi_policy);
	TestRepeatedIncludes(xxmi_policy);
	TestIniInFolder();
	TestIncludedKeyWarnings(xxmi_policy);
	TestDeprecatedSections(xxmi_policy);
	TestDeprecatedKeys(xxmi_policy);

	return 0;
}
