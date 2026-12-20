#pragma once

// Shared harness for the bare-assert test binaries (one main() per binary,
// no framework). EXPECT_* macros print file:line + the failed expression,
// plus both values for EXPECT_EQ, then fall through to libc assert(false):
// a failure keeps the existing standalone-abort + CTest-nonzero-exit mechanism.
// Bare assert stays available; migration is additive.
//
// Header-only on purpose: test binaries compile with no extra link units,
// so the gate's and CTest's link sets stay unchanged.

#include <cassert>
#include <cstdio>
#include <sstream>
#include <string>
#include <type_traits>

namespace xxmi_test_support {

// Renders one value for the failure message.
// Integers and chars stream directly;
// everything else gets a placeholder rather than risking a non-streamable type
// (pointers, wide strings) failing to compile.
template <typename T>
std::string Describe(const T &value)
{
	if constexpr (std::is_arithmetic_v<T> || std::is_same_v<T, char>) {
		std::ostringstream stream;
		stream << value;
		return stream.str();
	} else {
		return "<value>";
	}
}

[[noreturn]] inline void Fail(const char *file, const int line, const char *expression)
{
	std::fprintf(stderr, "%s:%d: check failed: %s\n", file, line, expression);
	std::fflush(stderr);
	assert(false && "test failure");
	std::abort(); // Unreachable when asserts are live (-DNDEBUG never ships).
}

template <typename L, typename R>
void FailEq(const char *file, const int line, const char *expression,
		const L &lhs, const R &rhs)
{
	std::fprintf(stderr, "%s:%d: check failed: %s\n  lhs = %s\n  rhs = %s\n",
			file, line, expression, Describe(lhs).c_str(), Describe(rhs).c_str());
	std::fflush(stderr);
	assert(false && "test failure");
	std::abort();
}

}

#define EXPECT_TRUE(cond) \
	do { if (!(cond)) ::xxmi_test_support::Fail(__FILE__, __LINE__, #cond); } while (0)

#define EXPECT_FALSE(cond) \
	do { if ((cond)) ::xxmi_test_support::Fail(__FILE__, __LINE__, "!(" #cond ")"); } while (0)

#define EXPECT_EQ(lhs, rhs) \
	do { \
		auto &&xxmi_lhs = (lhs); \
		auto &&xxmi_rhs = (rhs); \
		if (!(xxmi_lhs == xxmi_rhs)) \
			::xxmi_test_support::FailEq(__FILE__, __LINE__, #lhs " == " #rhs, \
					xxmi_lhs, xxmi_rhs); \
	} while (0)
