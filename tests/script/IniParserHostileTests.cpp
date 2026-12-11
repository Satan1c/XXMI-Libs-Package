// Hostile INI parser corpus: malformed lines, duplicate sections, CRLF
// values that keep the \r (trim set is " \t" only), and the "=value"
// line where the = is at position 0. Each quirk is pinned exactly so a
// future "fix" has to update the test deliberately.
#include "../../Script/Ini/IniParser.h"
#include "tests/test_support.h"

#include <sstream>
#include <string>
#include <vector>

using namespace xxmi;

namespace {
std::vector<std::wstring> warnings;

// Policy stub: everything is a Settings section, values parse, preamble is
// not a preamble, everything is a key line. Mirrors a permissive host.
const IniParsePolicy policy = {
	[](const std::wstring *, const std::wstring *, std::wstring *) { return false; },
	[](const wchar_t *) { return false; },
	[](const wchar_t *s) { return std::wstring_view(s) == L"Settings"; },
	[](const wchar_t *) { return false; },
	[](const wchar_t *, const wchar_t *) { return false; },
	[](std::wstring *, std::wstring *) { return true; },
	[](const std::wstring &message) { warnings.push_back(message); },
};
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

	EXPECT_EQ(warnings.size(), (size_t)5);
	EXPECT_EQ(warnings[0], std::wstring(L"Duplicate key found: key\n - [Settings] @ []\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Unknown section type\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[2], std::wstring(L"Malformed line: \"novalue\"\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[3], std::wstring(L"No value found for: \"empty =\"\n - [unclosed] @ []\n"));
	EXPECT_EQ(warnings[4], std::wstring(L"Duplicate section found\n - [Settings]\n"));

	EXPECT_EQ(sections.size(), (size_t)2);
	const auto &sec = sections.at(L"settings");
	EXPECT_EQ(sec.kv_map.size(), (size_t)1);
	EXPECT_EQ(sec.kv_map.at(L"key"), std::wstring(L"value")); // first definition wins
	EXPECT_EQ(sec.kv_vec.size(), (size_t)2); // dup-key line and no-= line skipped
	EXPECT_EQ(sections.count(L"unclosed"), (size_t)1); // section created before type warning
	EXPECT_TRUE(sections.at(L"unclosed").kv_map.empty());

	// CRLF: the value keeps the trailing \r. The trim set at IniParser.cpp
	// is " \t" only, so a CRLF file's values carry the carriage return
	// through to callers. Pin the latent behaviour:
	warnings.clear();
	IniSections crlf;
	std::wistringstream cs(L"[Settings]\r\nkey = value\r\n");
	ParseIniStream(crlf, cs, nullptr, policy);
	const auto &ckv = crlf.at(L"settings").kv_map;
	EXPECT_EQ(ckv.at(L"key"), std::wstring(L"value\r"));

	// Duplicate-section path clears the section; the next key line then
	// reports "Entry outside of section":
	warnings.clear();
	IniSections dup;
	std::wistringstream ds(L"[Settings]\nkey = v\n[Settings]\nkey2 = v2\n");
	ParseIniStream(dup, ds, nullptr, policy);
	EXPECT_EQ(warnings.size(), (size_t)2);
	EXPECT_EQ(warnings[0], std::wstring(L"Duplicate section found\n - [Settings]\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Entry outside of section: key2 = v2\n - []\n"));

	// A whitespace-only line between sections is skipped silently:
	warnings.clear();
	IniSections ws;
	std::wistringstream wss(L"[Settings]\n   \nkey = v\n");
	ParseIniStream(ws, wss, nullptr, policy);
	EXPECT_TRUE(warnings.empty());

	// "=value": the = sits at position 0, so find_last_not_of(" \t",
	// SIZE_MAX) returns npos and the whole line becomes the key. The value
	// is still split off. Pin the exact storage:
	warnings.clear();
	IniSections eq;
	std::wistringstream es(L"[Settings]\n=value\n");
	ParseIniStream(eq, es, nullptr, policy);
	const auto &eqkv = eq.at(L"settings").kv_map;
	EXPECT_EQ(eqkv.size(), (size_t)1);
	EXPECT_EQ(eqkv.begin()->first, std::wstring(L"=value"));
	EXPECT_EQ(eqkv.begin()->second, std::wstring(L"value"));

	// A bare "[" with no closing bracket previously threw std::out_of_range
	// from substr(npos, ...) (first == npos, last < first). It must now be
	// diagnosed like any other malformed line, not abort the parse. Pin the
	// warning text and that a following valid section still parses:
	warnings.clear();
	IniSections bare;
	std::wistringstream bs(L"[\nkey = v\n[Settings]\nkey = v\n");
	ParseIniStream(bare, bs, nullptr, policy);
	EXPECT_EQ(warnings.size(), (size_t)2);
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[\"\n"));
	EXPECT_EQ(warnings[1], std::wstring(L"Entry outside of section: key = v\n - []\n"));

	warnings.clear();
	IniSections bare2;
	std::wistringstream bs2(L"[   \n[Settings]\nkey = v\n");
	ParseIniStream(bare2, bs2, nullptr, policy);
	EXPECT_EQ(warnings.size(), (size_t)1);
	// The stream-level trim removes the trailing spaces, so the reported
	// line is "[" either way:
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[\"\n"));

	// "[]" also lands in the empty-name branch: the name is genuinely empty,
	// and creating a section called "" would be worse than diagnosing it:
	warnings.clear();
	IniSections empty_name;
	std::wistringstream es2(L"[]\n");
	ParseIniStream(empty_name, es2, nullptr, policy);
	EXPECT_EQ(warnings.size(), (size_t)1);
	EXPECT_EQ(warnings[0], std::wstring(L"Empty section name: \"[]\"\n"));
	EXPECT_TRUE(empty_name.empty());

	return 0;
}
