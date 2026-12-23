// Host-level INI access: integer saturation, bool keyword table,
// section miss logging.
// The host's policy is a settable function-pointer struct,
// so the evaluator/log sinks are stubbed here and the pure logic under IniHost.cpp is exercised directly.
#include "Script/Host/IniHost.h"
#include "Script/Ini/IniDocument.h"
#include "tests/test_support.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace xxmi;
using namespace xxmi::host;

namespace {
float stub_value = 0.0f;
int eval_calls = 0;
std::vector<std::wstring> warnings;
std::vector<std::wstring> debug_logs;

bool StubEvaluate(const wchar_t *, const wchar_t *, const std::wstring &,
		const std::wstring &, const wchar_t *, bool, bool &warned, bool &parsed, float &out)
{
	eval_calls++;
	warned = false;
	parsed = true;
	out = stub_value;
	return true;
}

void StubWarn(const std::wstring &m) { warnings.push_back(m); }
void StubLogDebug(const std::wstring &m) { debug_logs.push_back(m); }
void StubLogInt(const wchar_t *, int) {}
void StubLogBool(const wchar_t *, bool) {}
void StubLogFloat(const wchar_t *, float) {}

const std::wstring *StubNamespace(const wchar_t *section)
{
	static const std::wstring empty;
	(void)section;
	return &empty;
}
}

// An unordered_map keyed by these needs equal keys to hash equal, also for text outside ASCII:
void test_insensitive_keys_agree_on_hash()
{
	const std::vector<std::pair<std::wstring, std::wstring>> pairs = {
		{ L"Section", L"SECTION" },
		{ L"\u00c9cran", L"\u00e9cran" },
		{ L"\u0416", L"\u0436" },
		{ L"\u00df", L"SS" },
		{ L"\uff21", L"\uff41" },
	};

	for (const auto &[x, y] : pairs) {
		if (WStringInsensitiveEquality{}(x, y))
			EXPECT_EQ(WStringInsensitiveHash{}(x), WStringInsensitiveHash{}(y));
	}

	EXPECT_TRUE(WStringInsensitiveEquality{}(L"Section", L"SECTION"));
	EXPECT_FALSE(WStringInsensitiveEquality{}(L"Section", L"Sections"));
}

int main()
{
	constexpr IniHostPolicy policy = {
		.evaluate_expression = StubEvaluate, .warn = StubWarn, .log_debug = StubLogDebug, .log_int = StubLogInt, .log_bool = StubLogBool, .log_float = StubLogFloat, .section_namespace = StubNamespace,
		.log_info = nullptr, .fatal = nullptr, .log_narrow_setting = nullptr, .warn_narrow_value = nullptr,
	};
	SetIniHostPolicy(policy);

	test_insensitive_keys_agree_on_hash();

	// Integer conversion saturates and maps NaN to 0.
	// A non-literal value reaches the stub evaluator,
	// which returns the chosen float:
	IniSections sections;
	sections[L"s"].kv_map[L"k"] = L"expr";
	bool found = false;

	stub_value = 3e9f;
	EXPECT_EQ(GetIniInt(sections, L"s", L"k", -1, &found), std::numeric_limits<int>::max());
	EXPECT_TRUE(found);

	stub_value = -3e9f;
	EXPECT_EQ(GetIniInt(sections, L"s", L"k", -1, &found), std::numeric_limits<int>::min());
	EXPECT_TRUE(found);

	stub_value = std::nanf("");
	EXPECT_EQ(GetIniInt(sections, L"s", L"k", -1, &found), 0); // NaN -> 0
	EXPECT_TRUE(found);
	EXPECT_TRUE(eval_calls >= 3);

	// A float literal that underflows is zero, one that overflows is infinity,
	// and neither reaches the evaluator:
	eval_calls = 0;
	sections[L"s"].kv_map[L"f"] = L"1e-50";
	EXPECT_TRUE(GetIniFloat(sections, L"s", L"f", 1.0f, &found) == 0.0f);
	EXPECT_TRUE(found);

	sections[L"s"].kv_map[L"f"] = L"-1e-9999";
	const float negative_zero = GetIniFloat(sections, L"s", L"f", 1.0f, &found);
	EXPECT_TRUE(negative_zero == 0.0f && std::signbit(negative_zero));

	sections[L"s"].kv_map[L"f"] = L"1e50";
	EXPECT_TRUE(std::isinf(GetIniFloat(sections, L"s", L"f", 1.0f, &found)));
	EXPECT_EQ(eval_calls, 0);

	// Bool keyword table: all 8 keywords
	// (case-insensitive) resolve WITHOUT ever reaching the evaluator:
	eval_calls = 0;
	static constexpr struct KW { const wchar_t *text; bool expect; } keywords[] = {
		{.text = L"1", .expect = true}, {.text = L"true", .expect = true}, {.text = L"on", .expect = true}, {.text = L"yes", .expect = true},
		{.text = L"0", .expect = false}, {.text = L"false", .expect = false}, {.text = L"off", .expect = false}, {.text = L"no", .expect = false},
		{.text = L"TRUE", .expect = true}, {.text = L"On", .expect = true}, {.text = L"NO", .expect = false}, {.text = L"Off", .expect = false},
	};
	for (const auto &[text, expect] : keywords) {
		sections[L"s"].kv_map[L"b"] = text;
		bool bfound = false;
		const bool result = GetIniBool(sections, L"s", L"b", !expect, &bfound);
		EXPECT_TRUE(result == expect);
		EXPECT_TRUE(bfound);
	}
	EXPECT_EQ(eval_calls, 0); // keywords short-circuit before the evaluator

	// GetIniSection miss: empty vector + a logged warning naming the section:
	debug_logs.clear();
	IniSectionVector *out = nullptr;
	EXPECT_FALSE(GetIniSection(sections, &out, L"missing"));
	EXPECT_TRUE(out != nullptr && out->empty());
	EXPECT_EQ(debug_logs.size(), static_cast<size_t>(1));
	EXPECT_EQ(debug_logs[0],
		std::wstring(L"WARNING: GetIniSection() called on a section not in the ini_sections map: missing\n"));

	return 0;
}
