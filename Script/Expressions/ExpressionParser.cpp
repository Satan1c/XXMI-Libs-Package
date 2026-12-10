#include "ExpressionParser.h"

#include <cerrno>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cwchar>
#include <limits>
#include <system_error>

namespace xxmi {

using std::size_t;
using std::uint64_t;

static bool ParseBinaryLiterals(std::wstring_view input, size_t start, uint64_t& out, size_t& length)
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
float WcstofWithInfinity(const wchar_t* str, wchar_t** end)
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
static bool FromCharsResultMatchesWcstof(float value, const char* first, const char* last)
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
static bool TryParsePlainDecimal(std::wstring_view input, float& out, size_t& length)
{
	constexpr size_t max_literal_length = 64;
	char narrow[max_literal_length];
	size_t count = 0;

	for (wchar_t c : input)
	{
		bool literal_char = (c >= L'0' && c <= L'9') || c == L'.' || c == L'e' || c == L'E' || c == L'+' || c == L'-';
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
	std::from_chars_result result = std::from_chars(first, last, value);
	size_t parsed = static_cast<size_t>(result.ptr - narrow);
	if (result.ec != std::errc() || !FromCharsResultMatchesWcstof(value, first, result.ptr) || (parsed < input.size() && input[parsed] == L'#'))
		return false;

	out = value;
	length = parsed;
	return true;
}

// `input` must view a null-terminated buffer (a wstring or a suffix of one):
// the wcstof fallback reads up to the terminator, not up to input.size().
bool ParseFloatToken(std::wstring_view input, float& out, size_t& length)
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
	if (p[0] == L'0' && (p[1] == L'x'))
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

}
