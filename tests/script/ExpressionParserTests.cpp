// ExpressionParser hostile literals: denormals, infinity/NaN rejection,
// uppercase hex fallback, and the binary-literal digit-count boundary.
#include "Script/Expressions/ExpressionParser.h"
#include "tests/test_support.h"

#include <cmath>
#include <string>

using namespace xxmi;

namespace {

struct OutOfRangeLiteral { const wchar_t *text; bool zero; bool negative; };

void expect_out_of_range(const OutOfRangeLiteral &literal, const float value)
{
	EXPECT_TRUE(literal.zero ? value == 0.0f : std::isinf(value));
	EXPECT_EQ(std::signbit(value), literal.negative);
}

// Underflow is a signed zero and overflow is infinity, in decimal and hex,
// including exponents too large for any integer type:
void test_out_of_range_literals()
{
	static constexpr OutOfRangeLiteral literals[] = {
		{.text = L"1e-50", .zero = true, .negative = false},
		{.text = L"-1e-50", .zero = true, .negative = true},
		{.text = L"0x1p-200", .zero = true, .negative = false},
		{.text = L"1e-99999999999999999999", .zero = true, .negative = false},
		{.text = L"1e99999999999999999999", .zero = false, .negative = false},
		{.text = L"-1e50", .zero = false, .negative = true},
		{.text = L"0x1p+200", .zero = false, .negative = false},
	};

	for (const OutOfRangeLiteral &literal : literals) {
		const std::wstring text = literal.text;
		float value;
		std::size_t length;

		EXPECT_TRUE(TryParseFloatLiteral(text, value));
		expect_out_of_range(literal, value);

		EXPECT_TRUE(ParseFloatToken(text, value, length));
		expect_out_of_range(literal, value);
		EXPECT_EQ(length, text.size());
	}
}

// A mantissa too long for the from_chars fast path, offset by its exponent:
void test_long_mantissas()
{
	const std::wstring leading_zeros = L"0." + std::wstring(80, L'0') + L"1e+";
	float value;

	EXPECT_TRUE(TryParseFloatLiteral(leading_zeros + L"30", value));
	EXPECT_TRUE(value == 0.0f);

	EXPECT_TRUE(TryParseFloatLiteral(leading_zeros + L"130", value));
	EXPECT_TRUE(std::isinf(value));
}

}

int main()
{
	float value;
	std::size_t length;

	// Denormal accepted by the fast decimal path:
	EXPECT_TRUE(ParseFloatToken(L"1e-45", value, length));
	// Below the denormal floor it underflows to zero:
	EXPECT_TRUE(ParseFloatToken(L"1e-46", value, length));
	EXPECT_TRUE(value == 0.0f);
	EXPECT_TRUE(ParseFloatToken(L"5e-324", value, length));
	EXPECT_TRUE(value == 0.0f);

	test_out_of_range_literals();
	test_long_mantissas();

	// Infinity/NaN tokens are rejected by BOTH entry points:
	EXPECT_FALSE(ParseFloatToken(L"#INF", value, length));
	EXPECT_FALSE(ParseFloatToken(L"#NaN", value, length));
	EXPECT_FALSE(ParseFloatToken(L"-#INF", value, length));
	EXPECT_FALSE(TryParseFloatLiteral(L"#INF", value));
	EXPECT_FALSE(TryParseFloatLiteral(L"#NaN", value));

	// Uppercase hex float falls through to wcstof (0X1P3 == 8):
	EXPECT_TRUE(TryParseFloatLiteral(L"0X1P3", value));
	EXPECT_TRUE(value == 8.0f);

	// Binary literals: 64 digits parse, 65 are rejected
	// (ParseBinaryLiterals bails at length >= 64).
	// TryParseFloatLiteral rejects ALL binary literals
	// (no from_chars binary path):
	const std::wstring d64(64, L'1');
	const std::wstring d65(65, L'1');
	EXPECT_TRUE(ParseFloatToken(L"0b" + d64, value, length));
	EXPECT_TRUE(value > 0.0f);
	EXPECT_FALSE(ParseFloatToken(L"0b" + d65, value, length));
	EXPECT_FALSE(TryParseFloatLiteral(L"0b" + d64, value));
	EXPECT_FALSE(TryParseFloatLiteral(L"0b" + d65, value));

	return 0;
}
