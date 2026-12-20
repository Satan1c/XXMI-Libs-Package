#include "Script/Expressions/ExpressionLexer.h"

#include <cwctype>
#include <vector>

namespace xxmi {

size_t FindIdentifierTokenEnd(const std::wstring_view str, const size_t start, const OptionalChars identifier_flags)
{
	for (size_t i = start; i < str.size(); ++i)
	{
		const wchar_t c = str[i];

		// Test for valid identifier char.
		if (!is_identifier_char(c, identifier_flags))
			return i;
	}

	return str.size();
}

namespace {

enum class NamespaceState : uint8_t
{
	Waiting,            // No namespace prefix encountered yet.
	ParsingParent,      // Inside the first namespace segment (between the first and second '\').
	ParsingChild,       // Inside nested namespace path segments after the parent segment.
	ParsingIdentifier,  // Final segment; validation is delegated to the caller.
};

class NamespaceScanner
{
public:
	bool Consume(const wchar_t c, const std::wstring_view str, const size_t pos)
    {
		switch (state_)
		{
		case NamespaceState::Waiting:
			if (c == L'\\')
			{
				state_ = NamespaceState::ParsingParent;
				return true;
			}
			return false;

		case NamespaceState::ParsingParent:
			if (c == L'\\')
			{
				state_ = NamespaceState::ParsingChild;
				return true;
			}

			// The parent namespace segment may contain arbitrary characters.
			return true;

		case NamespaceState::ParsingChild:
			// Allow path-like namespaces (e.g. \path\to\mod.ini\var_name).
			if (c != L'\\')
			{
				// Nested namespace path segments allow identifier characters plus periods.
				// Hyphens are excluded because they may be interpreted as the minus operator.
				return is_identifier_char(c, static_cast<OptionalChars>(OptionalChars::PERIOD));
			}

			// A separator may either start another namespace segment or precede the final identifier segment.
			// Perform only a broad boundary check here; the caller performs the final syntax validation.
			if (IsFinalSegmentCandidate(str, pos + 1))
			{
				state_ = NamespaceState::ParsingIdentifier;
				return true;
			}

			// Another nested path segment follows.
			return true;

		case NamespaceState::ParsingIdentifier:
			// The remaining characters belong to the final identifier and are validated by the caller's identifier scanner.
			return false;
		}

		return false;
	}

private:
	static bool IsFinalSegmentCandidate(const std::wstring_view str, const size_t start)
	{
		if (start >= str.size())
			return false;

		for (size_t i = start; i < str.size(); ++i)
		{
			const wchar_t c = str[i];

			if (c == L'\\')
				return false;

			// Broad token-boundary check only. Actual syntax validation is performed later by the dedicated parser.
			if ((is_operator_char(c) && c != L'-') || iswspace(c))
				return false;
		}

		return true;
	}

	NamespaceState state_ = NamespaceState::Waiting;
};

}

size_t FindVariableTokenEnd(const std::wstring_view str, const size_t start)
{
	// Scans a variable token and returns the end position after performing minimal syntax validation:
	// 1. Ensures identifier characters match `[a-z_0-9]+`.
	// 2. Ensures an optional namespace is properly closed while allowing arbitrary characters in the parent namespace segment.
	NamespaceScanner namespace_scanner;

	for (size_t i = start; i < str.size(); ++i)
	{
		const wchar_t c = str[i];

		// Consume an optional leading namespace (e.g. "\namespace\" or "\path\like\namespace\").
		if (namespace_scanner.Consume(c, str, i))
			continue;

		// The remaining characters must be valid identifier characters.
		if (!is_identifier_char(c, OptionalChars::NONE))
			return i;
	}

	return str.size();
}

size_t FindResourceCopyTargetTokenEnd(const std::wstring_view str, const size_t start)
{
	// Scans a resource copy target token and returns the end position after performing minimal syntax validation:
	// 1. Ensures identifier characters match `[a-z_-.0-9]+`.
	// 2. Ensures an optional namespace is properly closed, while allowing arbitrary characters in the namespace name.
	// 3. Ensures optional bracket expressions are properly nested while allowing arbitrary characters inside them.
	// 4. Recognizes the optional member access operator (`->`) as part of the token.
	//
	// Note: Token prefixes ('@', '#', '$') are handled by the caller, so scanning begins after the prefix (`start = 1`).
	//
	// Example inputs: `ResourceFoo`, `ResourceFoo->Size`, `ResourceFoo->HashRegion($offset, $size)`,
	// `PoolFoo[$id]`, `PoolFoo[$id]->ElementFormat(BLENDINDICES, 0)`.
	std::vector<wchar_t> brackets;

	NamespaceScanner namespace_scanner;

	size_t end = str.size();

	for (size_t i = start; i < end; ++i)
	{
		const wchar_t c = str[i];

		if (!brackets.empty())
		{
			// Inside (...) or [...], accept all characters.
			// Nested bracket pairs are tracked so the expression is skipped as a whole.
			if (c == L'(')
				brackets.push_back(L')');
			else if (c == L'[')
				brackets.push_back(L']');
			else if (c == brackets.back())
				brackets.pop_back();

			continue;
		}

		// Outside of bracketed expressions.

		// Consume an optional leading namespace (e.g. "\namespace\" or "\path\like\namespace\").
		if (namespace_scanner.Consume(c, str, i))
			continue;

		// Start of a bracketed expression.
		if (c == L'(')
		{
			brackets.push_back(L')');
			continue;
		}
		if (c == L'[')
		{
			brackets.push_back(L']');
			continue;
		}

		if (c == L'-')
		{
			// Allow the member access operator ("->") as part of the token.
			if (i + 1 < end && str[i + 1] == L'>')
			{
				++i; // Consume '>'.
			}
			// Allow hyphen as part of identifier.
			continue;
		}

		// The remaining characters must be non-operator characters.
		// Spacing character outside namespace terminates a token.
		if (is_operator_char(c) || iswspace(c))
		{
			end = i;
			break;
		}
	}

	if (!brackets.empty())
		throw ExpressionSyntaxError(L"Unterminated bracket expression", end);

	return end;
}

bool HasPoolIndexRange(const std::wstring_view token)
{
	if (token.empty() || token.back() != L']')
		return false;

	const size_t open = token.find(L'[');
	if (open == std::wstring_view::npos)
		return false;

	// Only a colon directly inside the first bracket is a range:
	// in "$A[$B[0:1]]" it belongs to the index of the inner pool.
	int depth = 0;

	for (size_t i = open + 1; i < token.size(); ++i) {
		const wchar_t c = token[i];

		if (c == L'[' || c == L'(')
			++depth;
		else if (c == L']' || c == L')')
			--depth;
		else if (c == L':' && depth == 0)
			return true;
	}

	return false;
}

bool IsPoolIndexRange(const std::wstring_view text)
{
	if (!HasPoolIndexRange(text))
		return false;

	try {
		return FindResourceCopyTargetTokenEnd(text, 1) == text.size();
	} catch (const ExpressionSyntaxError &) {
		// An open bracket is not a token; the parser that reads the text reports it.
		return false;
	}
}

}
