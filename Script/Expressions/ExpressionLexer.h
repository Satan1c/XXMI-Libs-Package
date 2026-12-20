#pragma once

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <utility>

#include "Common/util_min.h"

namespace xxmi {

class ExpressionSyntaxError : public std::exception
{
public:
	std::wstring msg;
	size_t pos;

	ExpressionSyntaxError(std::wstring msg, const size_t pos) :
		msg(std::move(msg)), pos(pos)
	{}
};

enum class OptionalChars : uint8_t
{
	NONE   = 0b0000,
	HYPHEN = 0b0001,
	PERIOD = 0b0010,
	ALL    = 0b1111,
};
SENSIBLE_ENUM(OptionalChars);

inline bool is_identifier_char(const wchar_t c, const OptionalChars identifier_flags)
{
	if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_')
		return true;

	if (identifier_flags & OptionalChars::HYPHEN && c == L'-')
		return true;

	if (identifier_flags & OptionalChars::PERIOD && c == L'.')
		return true;

	return false;
}

inline bool is_operator_char(const wchar_t c)
{
	switch (c)
	{
	case L'=':
	case L'&':
	case L'|':
	case L'+':
	case L'-':
	case L'/':
	case L'*':
	case L'>':
	case L'<':
	case L'%':
	case L'!':
	case L'^':
	case L'~':
	case L'(':
	case L')':
	case L'[':
	case L']':
		return true;

	default:
		return false;
	}
}

size_t FindIdentifierTokenEnd(std::wstring_view str, size_t start = 0, OptionalChars identifier_flags = OptionalChars::NONE);
size_t FindVariableTokenEnd(std::wstring_view str, size_t start = 0);

// Throws ExpressionSyntaxError when a bracket is left open.
size_t FindResourceCopyTargetTokenEnd(std::wstring_view str, size_t start = 0);

// True for a target token like `PoolFoo[$a:$b]`: a colon inside the closing bracket pair.
bool HasPoolIndexRange(std::wstring_view token);

// True when the whole text is one such token, so no operator or second token follows it.
bool IsPoolIndexRange(std::wstring_view text);

inline constexpr const wchar_t *POOL_VARIABLE_RANGE_ERROR =
	L"A pool variable range is only allowed as `$PoolA[a:b] = $PoolB[c:d]` or `$PoolA[a:b] = expression`, with both bounds: ";

}
