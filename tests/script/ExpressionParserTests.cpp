// ExpressionParser hostile literals: denormals, infinity/NaN rejection,
// uppercase hex fallback, and the binary-literal digit-count boundary.
#include "../../Script/Expressions/ExpressionParser.h"
#include "tests/test_support.h"

#include <cmath>
#include <cfloat>
#include <string>

using namespace xxmi;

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

	// Underflow is a signed zero and overflow is infinity, in decimal and hex,
	// including exponents too large for any integer type:
	// A mantissa too long for the from_chars fast path, offset by its exponent:
	const std::wstring leading_zeros = L"0." + std::wstring(80, L'0') + L"1e+";
	const struct { const wchar_t* text; bool zero; bool negative; } literals[] = {
		{L"1e-50", true, false},
		{L"-1e-50", true, true},
		{L"0x1p-200", true, false},
		{L"1e-99999999999999999999", true, false},
		{L"1e99999999999999999999", false, false},
		{L"-1e50", false, true},
		{L"0x1p+200", false, false},
	};
	for (const auto& literal : literals)
	{
		const std::wstring text = literal.text;
		EXPECT_TRUE(TryParseFloatLiteral(text, value));
		EXPECT_TRUE(literal.zero ? value == 0.0f : std::isinf(value));
		EXPECT_EQ(std::signbit(value), literal.negative);

		EXPECT_TRUE(ParseFloatToken(text, value, length));
		EXPECT_TRUE(literal.zero ? value == 0.0f : std::isinf(value));
		EXPECT_EQ(std::signbit(value), literal.negative);
		EXPECT_EQ(length, text.size());
	}
	EXPECT_TRUE(TryParseFloatLiteral(leading_zeros + L"30", value));
	EXPECT_TRUE(value == 0.0f);
	EXPECT_TRUE(TryParseFloatLiteral(leading_zeros + L"130", value));
	EXPECT_TRUE(std::isinf(value));

	// Infinity/NaN tokens are rejected by BOTH entry points:
	EXPECT_FALSE(ParseFloatToken(L"#INF", value, length));
	EXPECT_FALSE(ParseFloatToken(L"#NaN", value, length));
	EXPECT_FALSE(ParseFloatToken(L"-#INF", value, length));
	EXPECT_FALSE(TryParseFloatLiteral(L"#INF", value));
	EXPECT_FALSE(TryParseFloatLiteral(L"#NaN", value));

	// Uppercase hex float falls through to wcstof (0X1P3 == 8):
	EXPECT_TRUE(TryParseFloatLiteral(L"0X1P3", value));
	EXPECT_TRUE(value == 8.0f);

	// Binary literals: 64 digits parse, 65 are rejected (ParseBinaryLiterals
	// bails at length >= 64). TryParseFloatLiteral rejects ALL binary
	// literals (no from_chars binary path):
	const std::wstring d64(64, L'1');
	const std::wstring d65(65, L'1');
	EXPECT_TRUE(ParseFloatToken(L"0b" + d64, value, length));
	EXPECT_TRUE(value > 0.0f);
	EXPECT_FALSE(ParseFloatToken(L"0b" + d65, value, length));
	EXPECT_FALSE(TryParseFloatLiteral(L"0b" + d64, value));
	EXPECT_FALSE(TryParseFloatLiteral(L"0b" + d65, value));

	return 0;
}
