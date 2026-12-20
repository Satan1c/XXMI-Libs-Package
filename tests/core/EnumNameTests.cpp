#include "Graphics/Common/EnumName.h"

#include <cassert>
#include <cwchar>

using namespace xxmi;
using namespace xxmi::core;

enum class TestFlags {
	INVALID = 0,
	A = 0b001,
	B = 0b010,
	C = 0b100,
};
SENSIBLE_ENUM(TestFlags)

static constexpr EnumName_t<const wchar_t*, TestFlags> TestFlagNames[] = {
	{ .name = L"a", .val = TestFlags::A },
	{ .name = L"b", .val = TestFlags::B },
	{ .name = L"c", .val = TestFlags::C },
	{ .name = nullptr, .val = TestFlags::INVALID },
};

int main()
{
	bool found;
	const TestFlags value = lookup_enum_val(TestFlagNames, L"A", 1, TestFlags::INVALID, &found);
	assert(found);
	assert(value == TestFlags::A);
	// Whole-string, case-insensitive path (_autoicmp):
	assert(lookup_enum_val(TestFlagNames, L"C", TestFlags::INVALID) == TestFlags::C);
	const wchar_t buf[] = L"b";
	assert(lookup_enum_val(TestFlagNames, buf, TestFlags::INVALID) == TestFlags::B);
	// Mismatched full string misses (not a prefix match):
	assert(lookup_enum_val(TestFlagNames, L"ab", TestFlags::INVALID) == TestFlags::INVALID);

	// Prefix path (_wcsnicmp semantics):
	wchar_t prefix[] = L"ab c";
	const TestFlags prefix_flags = lookup_enum_val(TestFlagNames, prefix, 1, TestFlags::INVALID);
	assert(prefix_flags & TestFlags::A && !(prefix_flags & TestFlags::B));

	bool miss_found = true;
	const TestFlags missing = lookup_enum_val(TestFlagNames, L"zzz", TestFlags::INVALID, &miss_found);
	assert(!miss_found && missing == TestFlags::INVALID);

	// Name lookup:
	assert(wcscmp(lookup_enum_name(TestFlagNames, TestFlags::B), L"b") == 0);
	assert(lookup_enum_name(TestFlagNames, static_cast<TestFlags>(0b1000)) == nullptr);

	// Narrow (const char*) name tables instantiate too
	// (the char* enum path in IniHandler.cpp): full-string,
	// case-insensitive and miss.
	{
		static constexpr EnumName_t<const char *, TestFlags> NarrowNames[] = {
			{ .name = "a", .val = TestFlags::A },
			{ .name = "b", .val = TestFlags::B },
			{ .name = nullptr, .val = TestFlags::INVALID },
		};
		assert(lookup_enum_val(NarrowNames, "b", TestFlags::INVALID) == TestFlags::B);
		assert(lookup_enum_val(NarrowNames, "B", TestFlags::INVALID) == TestFlags::B);
		assert(lookup_enum_val(NarrowNames, "zzz", TestFlags::INVALID) == TestFlags::INVALID);
	}
}
