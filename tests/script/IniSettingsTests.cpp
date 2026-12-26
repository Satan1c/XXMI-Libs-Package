// Settings readers over bound sections: parse,
// default and the warning each reader family emits on a rejected value.
// The host policy is stubbed to record warnings and "key=value" log lines;
// fatal misuse throws so it can be observed.
#include "Script/Host/IniHost.h"
#include "Script/Ini/IniSettings.h"
#include "tests/test_support.h"

#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace xxmi;

namespace {

std::vector<std::wstring> warnings;
std::vector<std::wstring> info_lines;
std::vector<std::string> narrow_info_values;

struct NarrowWarning {
	std::wstring prefix;
	std::string value;
	std::wstring suffix;
};

std::vector<NarrowWarning> narrow_warnings;

void StubWarn(const std::wstring &message) { warnings.push_back(message); }
void StubLogInfo(const std::wstring &message) { info_lines.push_back(message); }

// Record the raw bytes for non-ASCII fixtures and format the ASCII fixtures for the existing message checks.
void StubLogNarrowSetting(const std::wstring_view key, const std::string &value)
{
	narrow_info_values.push_back(value);
	info_lines.push_back(L"  " + std::wstring(key) + L"=" + std::wstring(value.begin(), value.end()) + L"\n");
}

void StubWarnNarrowValue(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	narrow_warnings.push_back({prefix, value, suffix});
	warnings.push_back(prefix + std::wstring(value.begin(), value.end()) + suffix);
}

void StubLogInt(const wchar_t *, int) {}
void StubLogBool(const wchar_t *, bool) {}
void StubLogFloat(const wchar_t *, float) {}
void StubFatal() { throw std::runtime_error("fatal"); }

void Reset()
{
	warnings.clear();
	info_lines.clear();
	narrow_info_values.clear();
	narrow_warnings.clear();
}

bool Fatals(void (*misuse)())
{
	try {
		misuse();
	} catch (const std::runtime_error &) {
		return true;
	}

	return false;
}

enum class Fruit { NONE, APPLE, PEAR };

constexpr EnumName_t<const wchar_t *, Fruit> wide_fruit[] = {
	{L"apple", Fruit::APPLE}, {L"pear", Fruit::PEAR}, {nullptr, Fruit::NONE},
};
constexpr EnumName_t<const char *, Fruit> narrow_fruit[] = {
	{"apple", Fruit::APPLE}, {"pear", Fruit::PEAR}, {nullptr, Fruit::NONE},
};

const wchar_t *plain_names[] = {L"off", L"low", L"high"};

IniSections sections;

void Add(const wchar_t *key, const wchar_t *value)
{
	sections[L"Sec"].kv_map[key] = value;
	std::wstring key_text(key), value_text(value), empty;
	sections[L"Sec"].kv_vec.emplace_back(std::move(key_text), std::move(value_text), empty, empty);
}

void Setup()
{
	const host::IniHostPolicy policy = {
		.evaluate_expression = nullptr, .warn = StubWarn, .log_debug = nullptr,
		.log_int = StubLogInt, .log_bool = StubLogBool, .log_float = StubLogFloat,
		.section_namespace = nullptr,
		.log_info = StubLogInfo, .fatal = StubFatal,
		.log_narrow_setting = StubLogNarrowSetting, .warn_narrow_value = StubWarnNarrowValue,
	};
	host::SetIniHostPolicy(policy);

	sections.clear();
	sections[L"Sec"].ini_namespace = L"mod.ini";
	Add(L"name", L"value");
	Add(L"number", L"42");
	Add(L"empty", L"");
	Add(L"flag", L"yes");
	Add(L"ratio", L"0.5");
	Add(L"hash", L"deadbeef");
	Add(L"badhash", L"zz");
	Add(L"prefixedhash", L"0x0123456789abcdef");
	Add(L"longhash", L"0x0123456789abcdef0");
	Add(L"twoprefixes", L"0x0x1");
	Add(L"onlyprefix", L"0x");
	Add(L"hex", L"ff");
	Add(L"badhex", L"12xy");
	Add(L"mode", L"pear");
	Add(L"prefixed", L"mode_high");
	Add(L"badmode", L"nope");
	Add(L"dup", L"one");
	Add(L"DUP", L"two");
	SetIniSettingsSections(sections);
	Reset();
}

void MisuseNullString()
{
	GetIniString(L"Sec", L"name", nullptr, static_cast<std::string *>(nullptr));
}

void MisuseLongDefault()
{
	wchar_t small[4];

	GetIniString(L"Sec", L"missing", L"toolong", small, 4);
}

}

static void TestStringReaders()
{
	wchar_t buffer[INI_SETTINGS_BUFFER];
	EXPECT_EQ(GetIniString(L"Sec", L"name", nullptr, buffer, INI_SETTINGS_BUFFER), 5);
	EXPECT_TRUE(std::wstring(buffer) == L"value");
	EXPECT_EQ(GetIniString(L"sec", L"NAME", nullptr, buffer, INI_SETTINGS_BUFFER), 5);

	EXPECT_EQ(GetIniString(L"Sec", L"missing", L"fallback", buffer, INI_SETTINGS_BUFFER), 8);
	EXPECT_TRUE(std::wstring(buffer) == L"fallback");
	EXPECT_EQ(GetIniString(L"Sec", L"missing", nullptr, buffer, INI_SETTINGS_BUFFER), 0);
	EXPECT_TRUE(buffer[0] == L'\0');
	EXPECT_TRUE(warnings.empty());

	wchar_t small[4];
	EXPECT_EQ(GetIniString(L"Sec", L"name", nullptr, small, 4), 3);
	EXPECT_TRUE(std::wstring(small) == L"val");
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_TRUE(warnings[0] == L"\"name=value\" too long\n - [Sec]\n");
	EXPECT_TRUE(Fatals(MisuseLongDefault));

	std::string narrow;
	EXPECT_TRUE(GetIniString(L"Sec", L"name", nullptr, &narrow));
	EXPECT_TRUE(narrow == "value");
	EXPECT_FALSE(GetIniString(L"Sec", L"missing", L"fallback", &narrow));
	EXPECT_TRUE(narrow == "fallback");
	EXPECT_FALSE(GetIniString(L"Sec", L"missing", nullptr, &narrow));
	EXPECT_TRUE(narrow.empty());

	info_lines.clear();
	EXPECT_TRUE(Fatals(MisuseNullString));
	EXPECT_TRUE(info_lines.size() == 1 && info_lines[0] == L"BUG: Misuse of GetIniString()\n");
}

static void TestStringLoggingAndMultipleKeys()
{
	wchar_t buffer[INI_SETTINGS_BUFFER];
	GetIniStringAndLog(L"Sec", L"name", nullptr, buffer, INI_SETTINGS_BUFFER);
	std::string narrow;
	GetIniStringAndLog(L"Sec", L"number", nullptr, &narrow);
	GetIniStringAndLog(L"Sec", L"missing", nullptr, buffer, INI_SETTINGS_BUFFER);

	EXPECT_EQ(info_lines.size(), static_cast<size_t>(2));
	EXPECT_TRUE(info_lines[0] == L"  name=value\n");
	EXPECT_TRUE(info_lines[1] == L"  number=42\n");

	const std::vector<std::wstring> values = GetIniStringMultipleKeys(L"Sec", L"dup");
	EXPECT_EQ(values.size(), static_cast<size_t>(2));
	EXPECT_TRUE(values[0] == L"one" && values[1] == L"two");
	EXPECT_TRUE(GetIniStringMultipleKeys(L"Nope", L"dup").empty());

	IniSectionVector *section = nullptr;
	GetIniSection(&section, L"Sec");
	EXPECT_EQ(section->size(), sections[L"Sec"].kv_vec.size());
}

static void TestNumericReaders()
{
	bool found = false;
	EXPECT_EQ(GetIniInt(L"Sec", L"number", -1, &found), 42);
	EXPECT_TRUE(found);
	EXPECT_EQ(GetIniInt(L"Sec", L"missing", -1, &found), -1);
	EXPECT_FALSE(found);
	EXPECT_TRUE(GetIniBool(L"Sec", L"flag", false, &found));
	EXPECT_TRUE(found);
	EXPECT_TRUE(GetIniFloat(L"Sec", L"ratio", 0.0f, &found) == 0.5f);
	EXPECT_TRUE(found);
	EXPECT_TRUE(warnings.empty());

	EXPECT_EQ(GetIniInt(L"Sec", L"empty", 7, &found), 7);
	EXPECT_FALSE(found);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_TRUE(warnings[0] == L"Unable to parse integer value for \"empty\" from empty string\n - [Sec] @ []\n");
}

static void TestHashAndHex()
{
	bool found = false;
	EXPECT_TRUE(GetIniHash(L"Sec", L"hash", 1, &found) == 0xdeadbeefULL);
	EXPECT_TRUE(found);
	EXPECT_TRUE(info_lines.back() == L"  hash=00000000deadbeef\n");
	EXPECT_TRUE(GetIniHash(L"Sec", L"missing", 9, &found) == 9);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.empty());

	EXPECT_TRUE(GetIniHash(L"Sec", L"badhash", 9, &found) == 9);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.back() == L"Hash parse error: badhash=zz\n - [Sec] @ [mod.ini]\n");

	EXPECT_TRUE(GetIniHash(L"Sec", L"prefixedhash", 9, &found) == 0x0123456789abcdefULL);
	EXPECT_TRUE(found);
	for (const wchar_t *key : { L"longhash", L"twoprefixes", L"onlyprefix" }) {
		EXPECT_TRUE(GetIniHash(L"Sec", key, 9, &found) == 9);
		EXPECT_FALSE(found);
	}

	EXPECT_EQ(GetIniHexString(L"Sec", L"hex", 1, &found), 0xff);
	EXPECT_TRUE(found);
	EXPECT_TRUE(info_lines.back() == L"  hex=ff\n");
	EXPECT_EQ(GetIniHexString(L"Sec", L"missing", 3, &found), 3);
	EXPECT_FALSE(found);

	EXPECT_EQ(GetIniHexString(L"Sec", L"badhex", 3, &found), 3);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.back() == L"Hex string parse error: badhex=12xy\n - [Sec] @ [mod.ini]\n");
}

static void TestEnumReaders()
{
	bool found = false;
	EXPECT_EQ(GetIniEnum(L"Sec", L"mode", 0, &found, nullptr, plain_names, 3, 0), 0);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.back() == L"Unrecognised Enum: mode=pear\n - [Sec]\n");

	EXPECT_EQ(GetIniEnum(L"Sec", L"prefixed", 0, &found, L"mode_", plain_names, 3, 0), 2);
	EXPECT_TRUE(found);
	EXPECT_TRUE(info_lines.back() == L"  prefixed=mode_high\n");
	EXPECT_EQ(GetIniEnum(L"Sec", L"prefixed", 5, &found, L"mode_", plain_names, 3, 2), 2);
	EXPECT_EQ(GetIniEnum(L"Sec", L"missing", 5, &found, nullptr, plain_names, 3, 0), 5);
	EXPECT_FALSE(found);

	EXPECT_EQ(ParseEnum(L"PREFIX_LOW", L"prefix_", plain_names, 3, 0), 1);
	EXPECT_EQ(ParseEnum(L"off", nullptr, plain_names, 3, 1 - 1), 0);
	bool threw = false;
	try {
		ParseEnum(L"off", nullptr, plain_names, 3, 1);
	} catch (const EnumParseError &) {
		threw = true;
	}
	EXPECT_TRUE(threw);

	EXPECT_EQ(GetIniBoolOrInt(L"Sec", L"flag", 0, &found), 1);
	EXPECT_EQ(GetIniBoolOrInt(L"Sec", L"number", 0, &found), 42);
	EXPECT_EQ(GetIniBoolIntOrEnum(L"Sec", L"prefixed", 0, &found, L"mode_", plain_names, 3, 0), 2);
	EXPECT_EQ(GetIniBoolIntOrEnum(L"Sec", L"flag", 0, &found, L"mode_", plain_names, 3, 0), 1);
	EXPECT_EQ(GetIniBoolIntOrEnum(L"Sec", L"number", 0, &found, L"mode_", plain_names, 3, 0), 42);
}

static void TestEnumClassReaders()
{
	bool found = false;
	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"mode", Fruit::NONE, &found, wide_fruit) == Fruit::PEAR);
	EXPECT_TRUE(found);
	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"mode", Fruit::NONE, &found, narrow_fruit) == Fruit::PEAR);
	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"missing", Fruit::APPLE, &found, wide_fruit) == Fruit::APPLE);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.empty());
	EXPECT_EQ(info_lines.size(), static_cast<size_t>(2));
	EXPECT_TRUE(info_lines[0] == L"  mode=pear\n");

	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"badmode", Fruit::APPLE, &found, wide_fruit) == Fruit::APPLE);
	EXPECT_FALSE(found);
	EXPECT_TRUE(warnings.back() == L"Unknown Enum: badmode=nope\n - [Sec]\n");
	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"badmode", Fruit::PEAR, &found, narrow_fruit) == Fruit::PEAR);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
}

static void TestUtf8Values()
{
	Add(L"twobyte", L"\u00e9");
	Add(L"threebyte", L"\u20ac");
	Add(L"dotless", L"\u0131");
	std::string value;
	std::wstring wide;

	EXPECT_TRUE(GetIniString(L"Sec", L"twobyte", nullptr, &value));
	EXPECT_TRUE(value == "\xc3\xa9");
	EXPECT_TRUE(GetIniString(L"Sec", L"threebyte", nullptr, &value));
	EXPECT_TRUE(value == "\xe2\x82\xac");
	EXPECT_TRUE(GetIniString(L"Sec", L"missing", L"d3dx_user.ini", &value) == false);
	EXPECT_TRUE(value == "d3dx_user.ini");

	EXPECT_TRUE(GetIniString(L"Sec", L"dotless", nullptr, &wide));
	EXPECT_TRUE(wide == L"\u0131");
	EXPECT_FALSE(GetIniString(L"Sec", L"missing", nullptr, &wide));
	EXPECT_TRUE(wide.empty());
}

static void TestSurrogateValues()
{
	const std::wstring lone = {static_cast<wchar_t>(0xD800), L'x'};
	std::string value;

	Add(L"lone", lone.c_str());
	EXPECT_TRUE(GetIniString(L"Sec", L"lone", nullptr, &value));
	EXPECT_TRUE(value == "\xef\xbf\xbdx");

	if constexpr (sizeof(wchar_t) == 2) {
		const std::wstring pair = {static_cast<wchar_t>(0xD83D), static_cast<wchar_t>(0xDE00)};

		Add(L"pair", pair.c_str());
		EXPECT_TRUE(GetIniString(L"Sec", L"pair", nullptr, &value));
		EXPECT_TRUE(value == "\xf0\x9f\x98\x80");
	}
}

static void TestNonAsciiDigitIsNotParsed()
{
	// U+0131 used to truncate to '1', so these parsed as valid numbers.
	Add(L"dotlesshash", L"\u0131");
	Add(L"dotlesshex", L"a\u0131");
	bool found = true;

	EXPECT_TRUE(GetIniHash(L"Sec", L"dotlesshash", 9, &found) == 9);
	EXPECT_FALSE(found);
	EXPECT_EQ(GetIniHexString(L"Sec", L"dotlesshex", 3, &found), 3);
	EXPECT_FALSE(found);
	EXPECT_EQ(narrow_warnings.size(), static_cast<size_t>(2));
	EXPECT_TRUE(narrow_warnings[0].value == "\xc4\xb1");
}

static void TestNarrowDiagnosticsPreserveBytes()
{
	// Diagnostics receive the reader's UTF-8 bytes unchanged.
	Add(L"narrowbytes", L"\u00c3\u00a9");
	const std::string expected = "\xc3\x83\xc2\xa9";
	std::string value;
	bool found = false;

	EXPECT_TRUE(GetIniStringAndLog(L"Sec", L"narrowbytes", nullptr, &value));
	EXPECT_TRUE(value == expected);
	EXPECT_EQ(narrow_info_values.size(), static_cast<size_t>(1));
	EXPECT_TRUE(narrow_info_values[0] == expected);

	EXPECT_TRUE(GetIniHash(L"Sec", L"narrowbytes", 9, &found) == 9);
	EXPECT_FALSE(found);
	EXPECT_EQ(GetIniHexString(L"Sec", L"narrowbytes", 3, &found), 3);
	EXPECT_FALSE(found);
	EXPECT_TRUE(GetIniEnumClass(L"Sec", L"narrowbytes", Fruit::NONE, &found, narrow_fruit) == Fruit::NONE);
	EXPECT_FALSE(found);

	EXPECT_EQ(narrow_warnings.size(), static_cast<size_t>(3));
	EXPECT_TRUE(narrow_warnings[0].prefix == L"Hash parse error: narrowbytes=");
	EXPECT_TRUE(narrow_warnings[1].prefix == L"Hex string parse error: narrowbytes=");
	EXPECT_TRUE(narrow_warnings[2].prefix == L"Unknown Enum: narrowbytes=");
	EXPECT_TRUE(narrow_warnings[0].suffix == L"\n - [Sec] @ [mod.ini]\n");
	EXPECT_TRUE(narrow_warnings[1].suffix == L"\n - [Sec] @ [mod.ini]\n");
	EXPECT_TRUE(narrow_warnings[2].suffix == L"\n - [Sec]\n");
	for (const auto &warning : narrow_warnings)
		EXPECT_TRUE(warning.value == expected);
}

static void TestLoggedNarrowValueHasNoLengthLimit()
{
	const std::wstring condition = std::wstring(INI_SETTINGS_BUFFER, L'(') + L"1" + std::wstring(INI_SETTINGS_BUFFER, L')');
	std::string value;

	Add(L"condition", condition.c_str());
	EXPECT_TRUE(GetIniStringAndLog(L"Sec", L"condition", nullptr, &value));
	EXPECT_EQ(value.size(), condition.size());
	EXPECT_TRUE(warnings.empty());
}

static void TestSectionNamespace()
{
	std::wstring ini_namespace;
	EXPECT_TRUE(get_section_namespace(L"Sec", &ini_namespace));
	EXPECT_TRUE(ini_namespace == L"mod.ini");
	EXPECT_FALSE(get_section_namespace(L"Missing", &ini_namespace));

	sections[L"Bare"];
	EXPECT_FALSE(get_section_namespace(L"Bare", &ini_namespace));
}

int main()
{
	Setup();
	TestStringReaders();

	Setup();
	TestStringLoggingAndMultipleKeys();

	Setup();
	TestNumericReaders();

	Setup();
	TestHashAndHex();

	Setup();
	TestEnumReaders();

	Setup();
	TestEnumClassReaders();

	Setup();
	TestUtf8Values();

	Setup();
	TestSurrogateValues();

	Setup();
	TestNonAsciiDigitIsNotParsed();

	Setup();
	TestNarrowDiagnosticsPreserveBytes();

	Setup();
	TestLoggedNarrowValueHasNoLengthLimit();

	Setup();
	TestSectionNamespace();

	return 0;
}
