// Host-level INI access: integer saturation, bool keyword table, section
// miss logging. The host's policy is a settable function-pointer struct,
// so the evaluator/log sinks are stubbed here and the pure logic under
// IniHost.cpp is exercised directly.
#include "../../Script/Host/IniHost.h"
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
int logged_ints = 0, logged_bools = 0, logged_floats = 0;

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
void StubLogInt(const wchar_t *, int) { logged_ints++; }
void StubLogBool(const wchar_t *, bool) { logged_bools++; }
void StubLogFloat(const wchar_t *, float) { logged_floats++; }

const std::wstring *StubNamespace(const wchar_t *section)
{
	static const std::wstring empty;
	(void)section;
	return &empty;
}
}

int main()
{
	const IniHostPolicy policy = {
		StubEvaluate, StubWarn, StubLogDebug, StubLogInt, StubLogBool, StubLogFloat, StubNamespace,
	};
	SetIniHostPolicy(policy);

	// Integer conversion saturates and maps NaN to 0. A non-literal value
	// reaches the stub evaluator, which returns the chosen float:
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

	// Bool keyword table: all 8 keywords (case-insensitive) resolve WITHOUT
	// ever reaching the evaluator:
	eval_calls = 0;
	struct KW { const wchar_t *text; bool expect; } keywords[] = {
		{L"1", true}, {L"true", true}, {L"on", true}, {L"yes", true},
		{L"0", false}, {L"false", false}, {L"off", false}, {L"no", false},
		{L"TRUE", true}, {L"On", true}, {L"NO", false}, {L"Off", false},
	};
	for (const auto &kw : keywords) {
		sections[L"s"].kv_map[L"b"] = kw.text;
		bool bfound = false;
		const bool result = GetIniBool(sections, L"s", L"b", !kw.expect, &bfound);
		EXPECT_TRUE(result == kw.expect);
		EXPECT_TRUE(bfound);
	}
	EXPECT_EQ(eval_calls, 0); // keywords short-circuit before the evaluator

	// GetIniSection miss: empty vector + a logged warning naming the section:
	debug_logs.clear();
	IniSectionVector *out = nullptr;
	EXPECT_FALSE(GetIniSection(sections, &out, L"missing"));
	EXPECT_TRUE(out != nullptr && out->empty());
	EXPECT_EQ(debug_logs.size(), (size_t)1);
	EXPECT_EQ(debug_logs[0],
		std::wstring(L"WARNING: GetIniSection() called on a section not in the ini_sections map: missing\n"));

	return 0;
}
