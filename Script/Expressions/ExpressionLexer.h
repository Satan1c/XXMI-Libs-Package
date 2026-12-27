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

// True for a token like `PoolFoo[$a:$b]->Volume` or `PoolFoo[*]->Volume`.
bool ReadsPoolIndexRange(std::wstring_view token);

inline constexpr const wchar_t *POOL_RANGE_READ_ERROR =
	L"A value is read from one pool element, as in `PoolFoo[$i]->Volume`, not from a range: ";

inline constexpr const wchar_t *POOL_VARIABLE_RANGE_ERROR =
	L"A pool variable range is only allowed as `$PoolA[a:b] = $PoolB[c:d]`, `param[a:b] = $PoolB[c:d]`, `x[a:b] = $PoolB[c:d]` or `$PoolA[a:b] = expression`, with both bounds: ";

}

namespace xxmi {

// "$x += 1" as handed to the assignment parser of its target:
// the target "$x", the operator "+" and the line as written.
struct CompoundAssignment {
	std::wstring target;
	std::wstring op;
	std::wstring line;
};

// Takes the key "$x +" and the value "1" (from "$x += 1") apart:
// fills target and op, and returns the right hand side in `rhs`.
// Returns false when the line is not a compound assignment.
bool SplitCompoundAssignment(const wchar_t *key, const std::wstring &val,
		CompoundAssignment &compound, std::wstring &rhs);

// Whitespace inside brackets belongs to a pool index ($Pool[$i + 1]);
// anywhere else it would leave junk next to the target ("$x ++= 1", "$x foo += 1").
bool IsSingleToken(const std::wstring &target);

}

// The text of an indexed ini param: `param[index]`, `x[row]` and the `[first:last]` range form.


namespace xxmi {

// The `x` of `x[row]`.
constexpr size_t COMPONENT_NAME_LENGTH = 1;

// Returns the offset of the `[` that opens an index, or 0 if target does not start with one.
size_t IndexedIniParamPrefixLength(std::wstring_view target);

// Returns the offset after the `]` matching the one opened at open, or 0 if unterminated.
// `separator` receives the offset of the `:` of a range, or npos.
size_t ScanIndexedIniParam(std::wstring_view target, size_t open, size_t *separator);

// The ini reader splits a line at its first `=`, which may be inside an index.
// Returns the offset of the `=` that follows the index instead, or `delimiter` for any other line.
size_t FindIndexedIniParamAssignmentDelimiter(std::wstring_view line, size_t delimiter);

}
