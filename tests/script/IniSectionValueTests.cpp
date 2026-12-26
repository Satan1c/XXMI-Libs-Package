#include "Script/Host/IniHost.h"
#include "Script/Ini/IniIncludes.h"
#include "Script/Ini/SectionParse.h"
#include "Script/Ini/IniSettings.h"
#include "Core/Variables/Variables.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <unordered_map>
#include <vector>

using namespace xxmi;

namespace {

IniSections sections;
std::vector<std::wstring> events;
std::unordered_map<std::wstring, FilterDesc> filters;
RecordingParseEnvironment environment;

void Record(const std::wstring &message)
{
	events.push_back(message);
}

void NarrowLog(const std::wstring_view key, const std::string &value)
{
	Record(L"  " + std::wstring(key) + L"=" + std::wstring(value.begin(), value.end()) + L"\n");
}

bool Evaluate(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring &raw,
		const wchar_t *type_name, const bool warn, bool &warned, bool &parsed, float &out)
{
	static const std::wstring ini_namespace;

	return EvaluateIniExpression(environment, ini_namespace, section, key, value, raw, type_name, warn, warned, parsed, out, Record);
}

void Add(const wchar_t *section, const wchar_t *key, const wchar_t *value,
		const wchar_t *raw = L"", const wchar_t *ini_namespace = L"")
{
	sections[section].kv_map[key] = value;
	sections[section].kv_vec.emplace_back(key, value, raw, ini_namespace);
}

void Reset()
{
	sections.clear();
	events.clear();
	filters.clear();
	SetIniSettingsSections(sections);

	host::SetIniHostPolicy({
		.evaluate_expression = nullptr,
		.warn = Record,
		.log_debug = nullptr,
		.log_int = nullptr,
		.log_bool = nullptr,
		.log_float = nullptr,
		.section_namespace = nullptr,
		.log_info = Record,
		.fatal = nullptr,
		.log_narrow_setting = NarrowLog,
		.warn_narrow_value = nullptr,
	});
}

bool ParseInitializer(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, float &out, const bool warn, const std::wstring *ini_namespace)
{
	EXPECT_EQ(std::wstring(section), std::wstring(L"Constants"));
	EXPECT_TRUE(warn);
	if (value == L"$source + 2") {
		EXPECT_EQ(*ini_namespace, std::wstring(L"Mods\\A.ini"));
		EXPECT_EQ(std::wstring(key), std::wstring(L"global persist $Value"));
		out = 7;
		return true;
	}
	return false;
}

void Compile(const wchar_t *id, ScriptProgram *pre, ScriptProgram *post, const wchar_t *keys[])
{
	EXPECT_TRUE(pre && post);
	EXPECT_EQ(std::wstring(keys[0]), std::wstring(L"hash"));
	EXPECT_EQ(std::wstring(keys[4]), std::wstring(L"disable_scissor"));
	EXPECT_TRUE(keys[6] == nullptr);
	pre->ini_section = id;
	Record(L"compile " + std::wstring(id));
}

void CompileLine(const wchar_t *id, const wchar_t *key, const wchar_t *value,
		ScriptProgram *program, const std::wstring *ini_namespace)
{
	EXPECT_EQ(std::wstring(key), std::wstring(L"run"));
	EXPECT_EQ(program->ini_section, std::wstring(id));
	EXPECT_EQ(*ini_namespace, sections[id].ini_namespace);
	Record(L"line " + std::wstring(value));
}

void Notice(const std::wstring &message)
{
	Record(message);
}

FilterDesc &FindFilter(const std::wstring &id)
{
	return filters[id];
}

bool HasEvent(const std::wstring &value)
{
	for (const auto &event : events)
		if (event == value)
			return true;
	return false;
}

}

static void TestConstants()
{
	Reset();
	command_list_globals.emplace(L"$old", ScriptVariable{L"$old", 12, VariableFlags::GLOBAL});
	persistent_variables.push_back(&command_list_globals.at(L"$old"));

	Add(L"Constants", L"global persist $Value", L"$source + 2", L"", L"Mods\\A.ini");
	Add(L"Constants", L"$Value", L"3", L"$Value = 3");
	Add(L"Constants", L"", L"", L"GLOBAL LOCKED $Other");
	Add(L"Constants", L"global $9invalid", L"");
	Add(L"Constants", L"global $Other", L"");
	Add(L"Constants", L"global $Failed", L"invalid");
	Add(L"Constants", L"x", L"1", L"x = 1");

	ParseConstantsSection(ParseInitializer);

	EXPECT_EQ(command_list_globals.size(), size_t(2));
	EXPECT_EQ(command_list_globals.at(L"$\\mods\\a.ini\\value").fval, 7.0f);
	EXPECT_EQ(command_list_globals.at(L"$other").fval, 0.0f);
	EXPECT_TRUE(command_list_globals.at(L"$other").flags & VariableFlags::LOCKED);
	EXPECT_EQ(persistent_variables.size(), size_t(1));
	EXPECT_EQ(persistent_variables.front(), &command_list_globals.at(L"$\\mods\\a.ini\\value"));

	const auto &commands = sections.at(L"Constants").kv_vec;
	EXPECT_EQ(commands.size(), size_t(2));
	EXPECT_EQ(commands[0].raw_line, std::wstring(L"$Value = 3"));
	EXPECT_EQ(commands[1].raw_line, std::wstring(L"x = 1"));
	EXPECT_EQ(events[0], std::wstring(L"[Constants]\n"));
	EXPECT_TRUE(HasEvent(L"  global $\\mods\\a.ini\\value=7.000000\n"));
	EXPECT_TRUE(HasEvent(L"Illegal Global Variable Name: \"$9invalid\"\n - [Constants] @ []\n"));
	EXPECT_TRUE(HasEvent(L"Redeclaration of $other\n - [Constants] @ []\n"));
}

static void TestShaderOverrides()
{
	Reset();
	ShaderOverrideMap overrides;
	overrides[0x1234].filter_index = 99;
	Add(L"ShaderOverrideA", L"hash", L"a");
	Add(L"ShaderOverrideA", L"allow_duplicate_hash", L"true");
	Add(L"ShaderOverrideA", L"model", L"ps_5_0");
	Add(L"ShaderOverrideA", L"filter_index", L"3");
	Add(L"ShaderOverrideA", L"disable_scissor", L"true");
	sections[L"ShaderOverrideA"].ini_namespace = L"mod.ini";
	Add(L"ShaderOverrideB", L"hash", L"a");
	Add(L"ShaderOverrideB", L"allow_duplicate_hash", L"false");
	Add(L"ShaderOverrideB", L"depth_filter", L"depth_active");
	Add(L"ShaderOverrideB", L"disable_scissor", L"false");
	Add(L"ShaderOverrideC", L"hash", L"b");
	Add(L"ShaderOverrideC", L"allow_duplicate_hash", L"overrule");
	Add(L"ShaderOverrideD", L"hash", L"b");
	Add(L"ShaderOverrideMissing", L"filter_index", L"7");

	ParseShaderOverrideSections(sections, overrides, Compile, CompileLine, Record, Record, Notice);

	EXPECT_EQ(overrides.size(), size_t(2));
	EXPECT_EQ(overrides.at(0xa).first_ini_section, std::wstring(L"ShaderOverrideA"));
	EXPECT_EQ(overrides.at(0xa).allow_duplicate_hashes, 0);
	EXPECT_EQ(overrides.at(0xa).depth_filter, DepthBufferFilter::DEPTH_ACTIVE);
	EXPECT_EQ(overrides.at(0xa).filter_index, FLT_MAX);
	EXPECT_EQ(overrides.at(0xa).backup_filter_index, FLT_MAX);
	EXPECT_TRUE(std::strcmp(overrides.at(0xa).model, "ps_5_0") == 0);
	EXPECT_EQ(overrides.at(0xb).allow_duplicate_hashes, 2);
	EXPECT_TRUE(HasEvent(L"line builtincustomshaderdisablescissorclipping"));
	EXPECT_TRUE(HasEvent(L"line builtincustomshaderenablescissorclipping"));
	EXPECT_TRUE(HasEvent(L"Possible Mod Conflict: Duplicate ShaderOverride hash=               a\n[ShaderOverrideA]\n[ShaderOverrideB]\nIf this is intentional, add allow_duplicate_hash=true or allow_duplicate_hash=overrule to suppress warning\n"));
	EXPECT_TRUE(HasEvent(L"Section missing Hash=\n - [ShaderOverrideMissing]\n"));
	EXPECT_FALSE(HasEvent(L"compile ShaderOverrideMissing"));

	bool notice_seen = false;
	for (const auto &event : events)
		if (event.starts_with(L"NOTICE: [ShaderOverrideB]")) {
			EXPECT_TRUE(event.find(L"[ShaderOverrideB]\nx = oD") != std::wstring::npos);
			notice_seen = true;
		}
	EXPECT_TRUE(notice_seen);
}

static size_t CountDuplicateWarnings()
{
	return std::ranges::count_if(events, [](const std::wstring &event) {
		return event.starts_with(L"Possible Mod Conflict");
	});
}

static void TestDuplicateShaderOverrides()
{
	ShaderOverrideMap overrides;

	Reset();
	for (const wchar_t *section : { L"ShaderOverrideA", L"ShaderOverrideB", L"ShaderOverrideC" })
		Add(section, L"hash", L"a");
	ParseShaderOverrideSections(sections, overrides, Compile, CompileLine, Record, Record, Notice);
	EXPECT_EQ(CountDuplicateWarnings(), size_t(2));

	// The last section speaks for the whole group.
	events.clear();
	Add(L"ShaderOverrideC", L"allow_duplicate_hash", L"overrule");
	ParseShaderOverrideSections(sections, overrides, Compile, CompileLine, Record, Record, Notice);
	EXPECT_EQ(CountDuplicateWarnings(), size_t(0));

	// true only counts when every section says so.
	events.clear();
	sections[L"ShaderOverrideC"].kv_map[L"allow_duplicate_hash"] = L"true";
	ParseShaderOverrideSections(sections, overrides, Compile, CompileLine, Record, Record, Notice);
	EXPECT_EQ(CountDuplicateWarnings(), size_t(2));
}

static void UseExpressions()
{
	host::IniHostPolicy policy = host::GetIniHostPolicy();
	policy.evaluate_expression = Evaluate;
	host::SetIniHostPolicy(policy);
}

static void TestBoolOrIntValues()
{
	const std::vector<std::pair<const wchar_t *, int>> values = {
		{ L"0", 0 }, { L"1", 1 }, { L"2", 2 }, { L"-1", -1 }, { L"3", 3 }, { L"1 + 1", 2 },
		{ L"true", 1 }, { L"On", 1 }, { L"yes", 1 }, { L"FALSE", 0 }, { L"off", 0 }, { L"no", 0 },
	};

	Reset();
	UseExpressions();

	for (const auto &[text, expected] : values) {
		bool found = false;
		sections[L"Rendering"].kv_map[L"setting"] = text;
		EXPECT_EQ(GetIniBoolOrInt(L"Rendering", L"setting", 7, &found), expected);
		EXPECT_TRUE(found);
	}

	for (const wchar_t *invalid : { L"", L"maybe" }) {
		bool found = true;
		sections[L"Rendering"].kv_map[L"setting"] = invalid;
		EXPECT_EQ(GetIniBoolOrInt(L"Rendering", L"setting", 7, &found), 7);
		EXPECT_FALSE(found);
	}
}

static void TestDuplicateHashNumbers()
{
	struct Case {
		const wchar_t *text;
		int expected;
		bool warns;
	};
	const std::vector<Case> cases = {
		{ L"0", 0, false }, { L"1", 1, false }, { L"2", 2, false }, { L"overrule", 2, false },
		{ L"3", 1, true }, { L"-1", 1, true }, { L"maybe", 0, true },
	};

	for (const auto &[text, expected, warns] : cases) {
		ShaderOverrideMap overrides;

		Reset();
		UseExpressions();
		Add(L"ShaderOverrideA", L"hash", L"a");
		Add(L"ShaderOverrideA", L"allow_duplicate_hash", text);
		ParseShaderOverrideSections(sections, overrides, Compile, CompileLine, Record, Record, Notice);
		EXPECT_EQ(overrides.at(0xa).allow_duplicate_hashes, expected);
		EXPECT_EQ(HasEvent(L"Unrecognised Enum: allow_duplicate_hash=" + std::wstring(text) + L"\n - [ShaderOverrideA]\n"), warns);
	}
}

static void TestFilters()
{
	Reset();
	Add(L"FilterA", L"match_format", L"DXGI_FORMAT_R8G8B8A8_UNORM");
	Add(L"FilterA", L"match_dhash", L"deadbeef");
	Add(L"FilterA", L"match_confidence", L"2");
	Add(L"FilterB", L"match_format", L"invalid");
	Add(L"FilterC", L"match_confidence", L"-0.5");
	Add(L"FilterD", L"match_format", L"28");
	sections[L"FilterEmpty"];

	ParseFilterSections(sections, FindFilter, Record, Record);

	EXPECT_EQ(filters.size(), size_t(5));
	EXPECT_EQ(filters.at(L"filtera").name, std::wstring(L"filtera"));
	EXPECT_EQ(filters.at(L"filtera").match_format, 28);
	EXPECT_EQ(filters.at(L"filtera").match_dhash, uint64_t(0xdeadbeef));
	EXPECT_EQ(filters.at(L"filtera").match_confidence, 1.0f);
	EXPECT_FALSE(filters.at(L"filtera").is_empty);
	EXPECT_EQ(filters.at(L"filterb").match_format, -1);
	EXPECT_TRUE(filters.at(L"filterb").is_empty);
	EXPECT_EQ(filters.at(L"filterc").match_confidence, 0.0f);
	EXPECT_FALSE(filters.at(L"filterc").is_empty);
	EXPECT_EQ(filters.at(L"filterd").match_format, 28);
	EXPECT_FALSE(filters.at(L"filterd").is_empty);
	EXPECT_EQ(filters.at(L"filterempty").match_confidence, 0.75f);
	EXPECT_TRUE(filters.at(L"filterempty").is_empty);
	EXPECT_TRUE(HasEvent(L"Unknown format \"invalid\" in match_format\n - [FilterB]\n"));
	EXPECT_EQ(std::count_if(events.begin(), events.end(), [](const std::wstring &event) {
		return event.find(L"nknown") != std::wstring::npos;
	}), 1);
	EXPECT_TRUE(HasEvent(L"  match_format=R8G8B8A8_UNORM\n"));
}

static void TestSoundPlayOptions()
{
	Reset();
	sections[L"SoundPlain"];
	Add(L"SoundStream", L"stream", L"true");
	Add(L"SoundStream", L"loop", L"1");
	Add(L"SoundOverlap", L"overlap", L"true");
	Add(L"SoundOverlap", L"stream", L"0");
	Add(L"SoundBoth", L"stream", L"true");
	Add(L"SoundBoth", L"overlap", L"true");
	Add(L"SoundLoopOverlap", L"loop", L"1");
	Add(L"SoundLoopOverlap", L"overlap", L"1");

	const SoundPlayOptions plain = ParseSoundPlayOptions(L"SoundPlain", Record);
	EXPECT_FALSE(plain.loop);
	EXPECT_FALSE(plain.overlap);
	EXPECT_FALSE(plain.stream);

	const SoundPlayOptions stream = ParseSoundPlayOptions(L"SoundStream", Record);
	EXPECT_TRUE(stream.loop);
	EXPECT_FALSE(stream.overlap);
	EXPECT_TRUE(stream.stream);

	const SoundPlayOptions overlap = ParseSoundPlayOptions(L"SoundOverlap", Record);
	EXPECT_TRUE(overlap.overlap);
	EXPECT_FALSE(overlap.stream);

	const std::wstring warning = L"A streamed sound has one voice, so overlap is ignored\n - [SoundBoth]\n";
	EXPECT_FALSE(HasEvent(warning));

	const SoundPlayOptions both = ParseSoundPlayOptions(L"SoundBoth", Record);
	EXPECT_FALSE(both.overlap);
	EXPECT_TRUE(both.stream);
	EXPECT_TRUE(HasEvent(warning));

	const std::wstring loop_warning = L"An overlapping sound plays once, so loop is ignored\n - [SoundLoopOverlap]\n";
	EXPECT_FALSE(HasEvent(loop_warning));

	const SoundPlayOptions loop_overlap = ParseSoundPlayOptions(L"SoundLoopOverlap", Record);
	EXPECT_FALSE(loop_overlap.loop);
	EXPECT_TRUE(loop_overlap.overlap);
	EXPECT_TRUE(HasEvent(loop_warning));
}

int main()
{
	TestConstants();
	TestShaderOverrides();
	TestDuplicateShaderOverrides();
	TestBoolOrIntValues();
	TestDuplicateHashNumbers();
	TestFilters();
	TestSoundPlayOptions();
	return 0;
}
