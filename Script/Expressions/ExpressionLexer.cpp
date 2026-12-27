#include "Script/Expressions/ExpressionLexer.h"
#include <cwctype>
#include <vector>
#include <cwchar>
#include "Core/Text.h"
#include "Script/Ini/IniDocument.h"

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

bool ReadsPoolIndexRange(const std::wstring_view token)
{
	const size_t member = token.rfind(L"]->");
	if (member == std::wstring_view::npos || !token.starts_with(L"pool"))
		return false;

	const std::wstring_view source = token.substr(0, member + 1);

	return source.ends_with(L"[*]") || HasPoolIndexRange(source);
}

}

namespace xxmi {

bool SplitCompoundAssignment(const wchar_t *key, const std::wstring &val,
		CompoundAssignment &compound, std::wstring &rhs)
{
	// Longest first so "<<" is not taken as "<":
	static const wchar_t *compound_operators[] = {
		L"**", L"//", L"<<", L">>", L"&&", L"||",
		L"+", L"-", L"*", L"/", L"%", L"&", L"|", L"^",
	};

	// The ini reader split "$x += 1" at the "=",
	// which leaves the operator at the end of the key:
	const size_t key_len = std::wcslen(key);
	for (const wchar_t *candidate : compound_operators) {
		const size_t len = std::wcslen(candidate);
		if (key_len > len && !std::wcscmp(key + key_len - len, candidate)) {
			compound.target.assign(key, key_len - len);
			compound.op = candidate;
			rhs = val;
			break;
		}
	}

	if (compound.op.empty() || rhs.empty())
		return false;

	// "$x +" keeps the space before the operator:
	compound.target.erase(compound.target.find_last_not_of(L" \t") + 1);
	return !compound.target.empty();
}

bool IsSingleToken(const std::wstring &target)
{
	int depth = 0;

	for (const wchar_t c : target) {
		if (c == L'[')
			depth++;
		else if (c == L']')
			depth--;
		else if (depth <= 0 && std::iswspace(c))
			return false;
	}

	return true;
}

}

namespace xxmi {

namespace {

constexpr std::wstring_view PARAM_NAME = L"param";
constexpr std::wstring_view POOL_KEYWORD = L"pool";
constexpr std::wstring_view RESOURCE_KEYWORD = L"resource";

bool KeywordPrecedes(const std::wstring_view target, const size_t pos, const std::wstring_view keyword)
{
	return pos > keyword.size() && StartsWithNoCase(target.substr(pos - keyword.size()), keyword);
}

bool StartsIniParamIndexNamespace(const std::wstring_view target, size_t pos)
{
	if (target[pos] != L'\\')
		return false;

	// Resource and pool references can put their type prefix before the namespace.
	if (KeywordPrecedes(target, pos, POOL_KEYWORD))
		pos -= POOL_KEYWORD.size();
	else if (KeywordPrecedes(target, pos, RESOURCE_KEYWORD))
		pos -= RESOURCE_KEYWORD.size();

	const wchar_t previous = target[pos - 1];
	return is_operator_char(previous) || std::iswspace(previous) ||
		std::wstring_view(L"$@#,:").find(previous) != std::wstring_view::npos;
}

}

size_t IndexedIniParamPrefixLength(const std::wstring_view target)
{
	if (target.size() > PARAM_NAME.size() && target[PARAM_NAME.size()] == L'[' &&
		StartsWithNoCase(target, PARAM_NAME))
		return PARAM_NAME.size();

	if (target.size() > COMPONENT_NAME_LENGTH && target[COMPONENT_NAME_LENGTH] == L'[' &&
		std::wstring_view(L"xyzwXYZW").find(target[0]) != std::wstring_view::npos)
		return COMPONENT_NAME_LENGTH;

	return 0;
}

size_t ScanIndexedIniParam(const std::wstring_view target, const size_t open, size_t *separator)
{
	size_t brackets = 1;
	size_t parentheses = 0;

	*separator = std::wstring_view::npos;

	for (size_t i = open + 1; i < target.size(); ++i) {
		// Explicit parent namespaces may contain bracket or separator characters.
		if (StartsIniParamIndexNamespace(target, i)) {
			const size_t end = target.find(L'\\', i + 1);

			if (end != std::wstring_view::npos) {
				i = end;
				continue;
			}
		}

		switch (target[i]) {
			case L'[':
				++brackets;
				break;
			case L']':
				if (--brackets == 0)
					return i + 1;
				break;
			case L'(':
				++parentheses;
				break;
			case L')':
				if (parentheses)
					--parentheses;
				break;
			case L':':
				if (brackets == 1 && parentheses == 0 && *separator == std::wstring_view::npos)
					*separator = i;
				break;
		}
	}

	return 0;
}

size_t FindIndexedIniParamAssignmentDelimiter(const std::wstring_view line, const size_t delimiter)
{
	const size_t prefix = TimingPrefixLength(line);

	const auto target = line.substr(prefix);
	const size_t open = IndexedIniParamPrefixLength(target);
	if (!open || prefix + open >= delimiter)
		return delimiter;

	size_t separator;
	const size_t end = ScanIndexedIniParam(target, open, &separator);
	// An equality or comparison inside an index is part of the assignment target.
	if (end && delimiter < prefix + end)
		return line.find(L'=', prefix + end);

	return delimiter;
}

}
