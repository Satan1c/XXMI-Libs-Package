#include "ExpressionParser.h"

#include <cerrno>
#include <cfloat>
#include <climits>
#include <charconv>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <limits>
#include <system_error>

namespace xxmi {

using std::size_t;
using std::uint64_t;

static bool ParseBinaryLiterals(const std::wstring_view input, size_t start, uint64_t& out, size_t& length)
{
	uint64_t value = 0;
	length = 0;

	for (; start < input.size(); ++start, ++length)
	{
		const wchar_t c = input[start];

		if (c != L'0' && c != L'1')
			break;

		// uint64_t can hold at most 64 binary digits.
		if (length >= 64)
			return false;

		value <<= 1;

		if (c == L'1')
			value |= 1;
	}

	if (length == 0)
		return false;

	out = value;
	return true;
}

// wcstof, with out-of-range results set here rather than left to the CRT:
// overflow is ±infinity, and underflow keeps the ±0 or denormal wcstof gives.
// MSVC documents HUGE_VALF as the largest representable float,
// so ±infinity on overflow is not taken for granted.
static float WcstofWithInfinity(const wchar_t* str, wchar_t** end)
{
	errno = 0;
	float out = std::wcstof(str, end);

	// An underflow result is below 1 in magnitude, an overflow result is not:
	if (errno == ERANGE && std::fabs(out) >= 1.0f)
		out = std::copysign(std::numeric_limits<float>::infinity(), out);

	return out;
}

// True if a from_chars result of zero or a denormal can be trusted.
// from_chars reports underflow differently from wcstof,
// so only a literal whose mantissa is all zeros is accepted as zero.
static bool FromCharsResultMatchesWcstof(const float value, const char* first, const char* last)
{
	if (std::fabs(value) >= FLT_MIN)
		return true;

	if (value != 0.0f)
		return false;

	for (const char* p = first; p != last && *p != 'e' && *p != 'E'; ++p)
	{
		if (*p >= '1' && *p <= '9')
			return false;
	}

	return true;
}

// Fast path for plain decimal literals ("1", "-.5", "1e-3") using from_chars.
// Returns false whenever wcstof could parse the text differently (hex, inf/nan,
// leading whitespace, rejected signs, over/underflow, denormals, "#INF" forms),
// so the caller falls back to wcstof and the results stay identical.
static bool TryParsePlainDecimal(const std::wstring_view input, float& out, size_t& length)
{
	constexpr size_t max_literal_length = 64;
	char narrow[max_literal_length];
	size_t count = 0;

	for (const wchar_t c : input)
	{
		const bool literal_char = (c >= L'0' && c <= L'9') || c == L'.' || c == L'e' || c == L'E' || c == L'+' || c == L'-';
		if (!literal_char)
		{
			// "0x" starts a hex float that wcstof would read as a whole.
			if (c == L'x' || c == L'X')
				return false;
			break;
		}

		if (count == max_literal_length)
			return false;

		narrow[count++] = static_cast<char>(c);
	}

	const char* first = narrow;
	const char* last = narrow + count;

	// wcstof accepts a leading '+' that from_chars rejects.
	if (count >= 2 && narrow[0] == '+' && ((narrow[1] >= '0' && narrow[1] <= '9') || narrow[1] == '.'))
		++first;

	float value;
	const std::from_chars_result result = std::from_chars(first, last, value);
	const size_t parsed = static_cast<size_t>(result.ptr - narrow);
	if (result.ec != std::errc() || !FromCharsResultMatchesWcstof(value, first, result.ptr) || (parsed < input.size() && input[parsed] == L'#'))
		return false;

	out = value;
	length = parsed;
	return true;
}

// `input` must view a null-terminated buffer (a wstring or a suffix of one):
// the wcstof fallback reads up to the terminator, not up to input.size().
bool ParseFloatToken(const std::wstring_view input, float& out, size_t& length)
{
	// Binary literal.
	if (input.size() >= 3 && input[0] == L'0' && input[1] == L'b')
	{
		std::uint64_t value;
		if (!ParseBinaryLiterals(input, 2, value, length))
			return false;

		out = static_cast<float>(value);
		length += 2; // Include the "0b" prefix.
		return true;
	}

	if (TryParsePlainDecimal(input, out, length))
		return true;

	wchar_t* end = nullptr;

	out = WcstofWithInfinity(input.data(), &end);

	if (end == input.data())
		return false;

	length = static_cast<std::size_t>(end - input.data());

	return true;
}

bool ParseHashToken(const std::wstring& input, uint64_t& out, size_t& length)
{
	out = 0;
	length = 0;

	const wchar_t* begin = input.c_str();
	const wchar_t* p = begin;

	// Optional 0x prefix.
	if (p[0] == L'0' && p[1] == L'x')
		p += 2;

	uint64_t value = 0;
	size_t digits = 0;

	for (; *p; ++p)
	{
		unsigned int digit;

		if (*p >= L'0' && *p <= L'9')
			digit = *p - L'0';
		else if (*p >= L'a' && *p <= L'f')
			digit = *p - L'a' + 10;
		else
			break;

		// Maximum 64-bit hash: 16 hexadecimal digits.
		if (digits >= 16)
			return false;

		value = (value << 4) | digit;
		++digits;
	}

	if (digits == 0)
		return false;

	out = value;
	length = static_cast<size_t>(p - begin);

	return true;
}

// std::from_chars only accepts narrow characters.
// Numeric literals are pure ASCII once the leading whitespace is skipped,
// so a value containing anything else is left to the expression parser.
// The whitespace set is iswspace, as wcstoll and wcstof used,
// and a single '+' is dropped since from_chars rejects it.
static bool NarrowNumericLiteral(const std::wstring& val, std::string& out)
{
	out.clear();
	out.reserve(val.size());

	size_t i = 0;
	while (i < val.size() && std::iswspace(val[i]))
		i++;

	for (; i < val.size(); i++)
	{
		if (val[i] > 0x7F)
			return false;
		out.push_back(static_cast<char>(val[i]));
	}

	// Leave the '+' of "+-5" or "++5" in place so from_chars rejects them.
	if (out.size() > 1 && out[0] == '+' && out[1] != '+' && out[1] != '-')
		out.erase(0, 1);

	return true;
}

// Returns true for a whole-string literal and sets ec from from_chars.
// An empty value counts as zero. On result_out_of_range, out is left untouched:
// The integer parser saturates it, and TryParseFloatLiteral falls back to wcstof.
// Returns false for anything else.
template <typename T, typename... Args>
static bool TryParseNumericLiteral(const std::wstring& val, std::string& narrow, T& out, std::errc& ec, Args... args)
{
	// wcstoll and wcstof read an empty value as a literal zero.
	if (val.empty())
	{
		out = T{};
		ec = std::errc{};
		narrow.clear();
		return true;
	}

	if (!NarrowNumericLiteral(val, narrow))
		return false;

	const char* first = narrow.data();
	const char* last = first + narrow.size();
	auto result = std::from_chars(first, last, out, args...);
	ec = result.ec;

	return result.ptr == last && ec != std::errc::invalid_argument;
}

// Hex floats (0x1p3) have no from_chars equivalent without stripping the prefix,
// so anything it rejects gets the wcstof it replaced; this keeps the accepted set.
// It also serves out_of_range literals: from_chars gives no value for them,
// and no way to tell overflow from underflow.
static bool TryParseFloatWithWcstof(const std::wstring& val, float& out)
{
	wchar_t* end = nullptr;
	out = WcstofWithInfinity(val.c_str(), &end);

	return *end == L'\0';
}

// Whole-string literal only: for callers that must not use the expression parser.
bool TryParseFloatLiteral(const std::wstring& val, float& out)
{
	std::string narrow;
	std::errc ec;

	if (TryParseNumericLiteral(val, narrow, out, ec) && ec != std::errc::result_out_of_range)
		return true;

	return TryParseFloatWithWcstof(val, out);
}

bool TryParseIntLiteral(const std::wstring &val, int &out)
{
	std::string narrow;
	std::errc ec;
	long long n = 0;

	if (TryParseNumericLiteral(val, narrow, n, ec, 10))
	{
		if (ec == std::errc::result_out_of_range)
		{
			// Saturate integer literal overflow.
			out = narrow[0] == '-' ? INT_MIN : INT_MAX;
		}
		else
		{
			if (n < INT_MIN)
				out = INT_MIN;
			else if (n > INT_MAX)
				out = INT_MAX;
			else
				out = static_cast<int>(n);
		}
		return true;
	}

	return false;
}

}
