#include "../../../Platform/Windows/lock.h"

#include "CommandList.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "../../../Script/Expressions/ExpressionParser.h"

using xxmi::ParseFloatToken;
using xxmi::ParseHashToken;

#pragma region Tokenization


#pragma region CommandLexer

class CommandListSyntaxError: public exception
{
public:
	wstring msg;
	size_t pos;

	CommandListSyntaxError(wstring msg, size_t pos) :
		msg(msg), pos(pos)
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

static inline bool is_identifier_char(wchar_t c, OptionalChars identifier_flags)
{
	if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_')
		return true;

	if ((identifier_flags & OptionalChars::HYPHEN) && c == L'-')
		return true;

	if ((identifier_flags & OptionalChars::PERIOD) && c == L'.')
		return true;

	return false;
}

static inline bool is_operator_char(wchar_t c)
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

static size_t FindIdentifierTokenEnd(std::wstring_view str, const size_t start = 0, OptionalChars identifier_flags = OptionalChars::NONE)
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
	bool Consume(wchar_t c, std::wstring_view str, size_t pos)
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
				return is_identifier_char(c, OptionalChars(OptionalChars::PERIOD));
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
	static bool IsFinalSegmentCandidate(std::wstring_view str, size_t start)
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

private:
	NamespaceState state_ = NamespaceState::Waiting;
};

static size_t FindVariableTokenEnd(std::wstring_view str, size_t start = 0)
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

static size_t FindResourceCopyTargetTokenEnd(std::wstring_view str, size_t start = 0)
{
	// Scans a resource copy target token and returns the end position after performing minimal syntax validation:
	// 1. Ensures identifier characters match `[a-z_-.0-9]+`.
	// 2. Ensures an optional namespace is properly closed, while allowing arbitrary characters in the namespace name.
	// 3. Ensures optional bracket expressions are properly nested while allowing arbitrary characters inside them.
	// 4. Recognizes the optional member access operator (`->`) as part of the token.
	//
	// Note: Token prefixes ('@', '#', '$') are handled by the caller, so scanning begins after the prefix (`start = 1`).
	//
	// Example inputs:
	//   ResourceFoo
	//   ResourceFoo->Size
	//   ResourceFoo->HashRegion($offset, $size)
	//   PoolFoo[$id]
	//   PoolFoo[$id]->ElementFormat(BLENDINDICES, 0)
	std::vector<wchar_t> brackets;

	NamespaceScanner namespace_scanner;

	size_t end = str.size();

	for (size_t i = start; i < end; ++i)
	{
		const wchar_t c = str[i];

		if (!brackets.empty())
		{
			// Inside (...) or [...], accept all characters while tracking
			// nested bracket pairs so the expression is skipped as a whole.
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
				continue;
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
		throw CommandListSyntaxError(L"Unterminated bracket expression", end);

	return end;
}

#pragma endregion CommandLexer


#pragma region CommandArgumentReader

bool CommandArgumentReader::PeekToken(wstring* token, PeekMode mode)
{
	if (!m_has_peek_token || m_peek_mode != mode)
	{
		// Cache the last peeked token so PeekToken() can be called repeatedly
		// without rescanning the input until ConsumeToken() advances the parser.
		m_peek_start_pos = m_pos;
		m_peek_mode = mode;

		if (!GetTokenInternal(m_pos, &m_peek_token, &m_peek_end_pos, mode))
		{
			m_peek_start_pos = 0;
			m_peek_end_pos = 0;
			return false;
		}

		m_has_peek_token = true;
	}

	*token = m_peek_token;
	return true;
}

bool CommandArgumentReader::ConsumeToken()
{
	if (!m_has_peek_token)
	{
		if (!GetTokenInternal(m_pos, &m_peek_token, &m_peek_end_pos))
			return false;
	}

	m_pos = m_peek_end_pos;

	m_has_peek_token = false;
	m_peek_token.clear();
	m_peek_start_pos = 0;
	m_peek_end_pos = 0;

	return true;
}

bool CommandArgumentReader::GetToken(wstring* token, PeekMode mode)
{
	if (!PeekToken(token, mode))
		return false;

	ConsumeToken();

	LogDebugW(L"  Token: '%ls'\n", token->c_str());

	return true;
}

bool CommandArgumentReader::GetVariable(CommandListVariable*& out, bool is_source, PeekMode mode)
{
	wstring token;

	if (!PeekToken(&token, mode))
		return false;

	if (token[0] != L'$')
	{
		SetError(L"Expected variable, got: " + token, m_peek_start_pos);
		return false;
	}

	if (is_source && FindVariableTokenEnd(token, 1) != token.size())
	{
		SetError(L"Invalid variable: " + token, m_peek_start_pos);
		return false;
	}

	if ((!(m_scope && find_local_variable(token, m_scope, &out))) &&
		!xxmi::find_global_variable(token, m_ini_namespace, &out))
	{
		SetError(!m_scope
			? L"Unknown global variable: " + token
			: L"Unknown variable: " + token,
			m_peek_start_pos);
		return false;
	}

	if (out->flags & VariableFlags::LOCKED) {
		SetError(L"Unable to assign value to <locked> variable: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	LogDebugW(L"  Variable: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode, bool validate, bool allow_range)
{
	wstring token;

	if (!PeekToken(&token, mode))
		return false;

	bool has_prefix = token[0] == L'$' || token[0] == L'@' || token[0] == L'#';

	if (is_source && validate && FindResourceCopyTargetTokenEnd(token, has_prefix ? 1 : 0) != token.size())
	{
		SetError(L"Invalid target: " + token, m_peek_start_pos);
		return false;
	}

	if (!out->ParseTarget(token.c_str(), is_source, m_ini_namespace, m_scope, true, allow_range))
	{
		SetError(L"Unknown target: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	LogDebugW(L"  ResourceCopyTarget: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::GetFilter(ResourceFilterTarget* out, bool is_source, PeekMode mode, bool validate)
{
	wstring token;

	if (!PeekToken(&token, mode))
		return false;

	if (validate && FindResourceCopyTargetTokenEnd(token, 0) != token.size())
	{
		SetError(L"Invalid filter: " + token, m_peek_start_pos);
		return false;
	}

	if (!out->ParseTarget(token.c_str(), is_source, m_ini_namespace, m_scope))
	{
		SetError(L"Unknown filter: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	LogDebugW(L"  ResourceFilterTarget: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::GetFloat(float* out)
{
	wstring token;

	if (!PeekToken(&token))
		return false;

	size_t len;

	if (!ParseFloatToken(token, *out, len) || len != token.size())
	{
		SetError(L"Invalid float: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	LogDebugW(L"  Float: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::GetHash(uint64_t* out)
{
	wstring token;

	if (!PeekToken(&token))
		return false;

	size_t len;

	if (!ParseHashToken(token, *out, len) || len != token.size())
	{
		SetError(L"Invalid hash: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	LogDebugW(L"  Hash: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::GetExpression(unique_ptr<CommandListExpression>* out)
{
	wstring token;

	if (!PeekToken(&token, PeekMode::Argument))
		return false;

	auto expression = make_unique<CommandListExpression>();

	if (!expression->parse(&token, m_ini_namespace, m_scope))
		return false;

	ConsumeToken();

	*out = std::move(expression);

	LogDebugW(L"  Expression: '%ls'\n", token.c_str());

	return true;
}

bool CommandArgumentReader::ConsumeSeparator(SeparatorMode separator_mode)
{
	// Consumes the separator expected between arguments.
	// The parser does not infer separator style; callers specify whether
	// arguments are whitespace- or comma-separated.
	switch (separator_mode)
	{
	case SeparatorMode::Comma:
	{
		size_t pos = m_pos;

		SkipWhitespace();

		if (m_pos >= m_input.size() || m_input[m_pos] != L',')
		{
			SetError(L"Expected ',' between arguments", pos);
			return false;
		}

		m_pos++;

		SkipWhitespace();

		return true;
	}

	case SeparatorMode::Space:
	{
		size_t start = m_pos;

		SkipWhitespace();

		if (m_pos == start)
		{
			SetError(L"Expected whitespace between arguments", start);
			return false;
		}

		return true;
	}
	}

	SetError(L"Internal parser error", m_pos);
	return false;
}

bool CommandArgumentReader::Finished()
{
	size_t pos = m_pos;

	while (pos < m_input.size())
	{
		wchar_t c = m_input[pos];

		if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
		{
			SetError(L"Unexpected trailing input", pos);
			return false;
		}

		pos++;
	}

	return true;
}

bool CommandArgumentReader::Fail() const
{
	const wchar_t* error = m_error.empty() ? L"Unknown syntax error" : m_error.c_str();

	wstring prefix = L"Syntax Error in `" + wstring(m_command) + L"` command: `";

	LogOverlayW(LOG_WARNING_MONOSPACE,
		L"%ls%ls`\n"
		L"%*s^ %ls\n"
		L"  [%ls] @ [%ls]\n",
		prefix.c_str(), m_input.c_str(),
		(int)(std::min(prefix.size() + m_error_pos, prefix.size() + m_input.size())), L"", error,
		m_section, m_ini_namespace->c_str());

	return false;
}

void CommandArgumentReader::SetError(const wstring& error, size_t pos)
{
	// Preserve the first syntax error encountered, since subsequent
	// parsing failures are typically a consequence of the original one.
	if (!m_error.empty())
		return;

	m_error = error;
	m_error_pos = pos;
}

void CommandArgumentReader::SkipWhitespace()
{
	while (m_pos < m_input.size())
	{
		wchar_t c = m_input[m_pos];

		if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
			break;

		m_pos++;
	}
}

bool CommandArgumentReader::GetTokenInternal(size_t pos, wstring* token, size_t* token_trimmed_end_pos, PeekMode mode)
{
	// Scan until the next argument delimiter while respecting:
	//
	//   - quoted strings
	//   - escaped characters (namespaces)
	//   - nested [] blocks
	//   - nested () blocks
	//
	// Delimiters only terminate a token when not inside any nested structure.

	// token_trimmed_end_pos receives the position immediately after the
	// token, excluding trailing whitespace but before any separator.

	while (pos < m_input.size() && iswspace(m_input[pos]))
		pos++;

	size_t start = pos;

	int square_depth = 0;
	int paren_depth = 0;
	bool escaped = false;
	bool quoted = false;

	while (pos < m_input.size())
	{
		wchar_t c = m_input[pos];

		if (escaped)
		{
			escaped = false;
			pos++;
			continue;
		}

		if (c == L'\\')
		{
			escaped = true;
			pos++;
			continue;
		}

		if (c == L'"')
		{
			quoted = !quoted;
			pos++;
			continue;
		}

		if (!quoted)
		{
			switch (c)
			{
			case L'[':
				square_depth++;
				break;

			case L']':
				if (square_depth > 0)
					square_depth--;
				break;

			case L'(':
				paren_depth++;
				break;

			case L')':
				if (paren_depth > 0)
					paren_depth--;
				break;

			default:
				if (square_depth == 0 && paren_depth == 0)
				{
					// Exit the scan while sharing the validation and trimming logic below.
					if (mode == PeekMode::Token && (c == L',' || iswspace(c)))
						goto end;

					if (mode == PeekMode::Argument && c == L',')
						goto end;
				}
			}
		}

		pos++;
	}

end:

	if (quoted)
	{
		SetError(L"Unterminated string literal", pos);
		return false;
	}

	if (square_depth || paren_depth)
	{
		SetError(L"Unbalanced brackets", pos);
		return false;
	}

	size_t end = pos;

	while (end > start && iswspace(m_input[end - 1]))
		end--;

	if (end == start)
	{
		SetError(L"Expected argument", start);
		return false;
	}

	*token = m_input.substr(start, end - start);

	if (token_trimmed_end_pos)
		*token_trimmed_end_pos = end;

	return true;
}

#pragma endregion CommandArgumentReader


static constexpr std::wstring_view function_tokens[] = {
	L"countbits",

	L"sin",
	L"cos",
	L"tan",
	L"asin",
	L"acos",
	L"atan",

	L"abs",
	L"sign",
	L"ceil",
	L"floor",
	L"trunc",
	L"round",
	L"frac",

	L"sqrt",
	L"rsqrt",

	L"exp",
	L"exp2",
	L"log",
	L"log2",

	L"saturate",

	L"random"
};

static constexpr std::wstring_view operator_tokens[] = {
	// Three character tokens first:
	L"===", L"!==",
	// Two character tokens next:
	L"<<", L">>", L"==", L"!=", L"//", L"<=", L">=", L"&&", L"||", L"**",
	// Single character tokens last:
	L"(", L")", L"!", L"~", L"&", L"|", L"^", L"*", L"/", L"%", L"+", L"-", L"<", L">",
};

enum CommandListOperatorMask
{
	OP_UNARY = 1 << 0,
	OP_EXPONENT = 1 << 1,
	OP_MULTIPLICATION = 1 << 2,
	OP_ADD_SUBTRACT = 1 << 3,
	OP_SHIFT = 1 << 4,
	OP_RELATIONAL = 1 << 5,
	OP_EQUALITY = 1 << 6,
	OP_BITWISE_AND = 1 << 7,
	OP_BITWISE_XOR = 1 << 8,
	OP_BITWISE_OR = 1 << 9,
	OP_AND = 1 << 10,
	OP_OR = 1 << 11
};

static uint32_t GetOperatorMask(const wchar_t* token, size_t length)
{
	if (length == 1) {
		switch (token[0]) {
		case L'!':
		case L'~':
			return OP_UNARY;

		case L'+':
		case L'-':
			return OP_UNARY | OP_ADD_SUBTRACT;

		case L'*':
		case L'/':
		case L'%':
			return OP_MULTIPLICATION;

		case L'<':
		case L'>':
			return OP_RELATIONAL;

		case L'&':
			return OP_BITWISE_AND;

		case L'^':
			return OP_BITWISE_XOR;

		case L'|':
			return OP_BITWISE_OR;
		}
	}
	else if (length == 2) {
		if (!wcsncmp(token, L"**", 2))
			return OP_EXPONENT;

		if (!wcsncmp(token, L"//", 2))
			return OP_MULTIPLICATION;

		if (!wcsncmp(token, L"<<", 2) || !wcsncmp(token, L">>", 2))
			return OP_SHIFT;

		if (!wcsncmp(token, L"<=", 2) || !wcsncmp(token, L">=", 2))
			return OP_RELATIONAL;

		if (!wcsncmp(token, L"==", 2) || !wcsncmp(token, L"!=", 2))
			return OP_EQUALITY;

		if (!wcsncmp(token, L"&&", 2))
			return OP_AND;

		if (!wcsncmp(token, L"||", 2))
			return OP_OR;
	}
	else if (length == 3) {
		if (!wcsncmp(token, L"===", 3) || !wcsncmp(token, L"!==", 3))
			return OP_EQUALITY;
	}

	return 0;
}

// Returns the operator token at the start of `remain`, or an empty view when there is none.
// The result aliases operator_tokens, so its data() remains null terminated.
static std::wstring_view lex_operator(std::wstring_view remain)
{
	for (std::wstring_view op : operator_tokens)
	{
		if (remain.starts_with(op))
			return op;
	}

	return {};
}

// Same for function names,
// which are only operators when applied to a parenthesised argument.
static std::wstring_view lex_function(std::wstring_view remain)
{
	for (std::wstring_view fn : function_tokens)
	{
		if (remain.size() > fn.size() && remain.starts_with(fn) && remain[fn.size()] == L'(')
			return fn;
	}

	return {};
}

// Lexes and constructs the operand at the start of `remain`, which must not begin with whitespace.
// Returns the number of characters consumed, and throws CommandListSyntaxError when nothing matches.
//
// Where a token ends cannot be decided before knowing what it is:
// `vb0->stride` ends the identifier at the arrow,
// while a target may itself contain hyphens, brackets and namespace separators.
// The boundary search therefore stays paired with the parse_* chain,
// instead of running as a separate lexing pass.
//
// `token` is the caller's working token, shared across calls:
// it carries the candidate into each parse_* attempt,
// and the "Unrecognised identifier" message shows the last candidate it held.
static size_t lex_operand(std::wstring_view remain, CommandListOperand* operand, wstring& token, const wstring* ini_namespace, CommandListScope* scope)
{
	// Numeric Literal
	if (std::isdigit(remain[0]) || remain[0] == L'.')
	{
		// - Supported inputs: DECIMAL 0.0001, HEX 0x0001, BIN 0b0001.
		// - Must tokenise subtraction operation first.
		// - Static optimisation will merge unary negation.
		// - Special literals (inf, nan, etc) are being parsed last.
		size_t float_len = remain.size();

		if (operand->parse_float(remain, ini_namespace, scope, float_len))
		{
			token.assign(remain.substr(0, float_len));
			LogDebug("      Float: \"%S\"\n", token.c_str());
			return float_len;
		}

		throw CommandListSyntaxError(L"Float not recognized: " + wstring(remain), operand->token_pos);
	}

	// Variable
	if (remain[0] == L'$')
	{
		const bool is_pool_variable_candidate = remain.size() >= 6 && remain.starts_with(L"$pool");

		if (is_pool_variable_candidate)
		{
			// More loose pool variable identifier match with hyphens, brackets and UTF-8.
			// Allows strings like `$Pool\path like\namespace\chars_UTF-8[$index]`.
			size_t pool_len = FindResourceCopyTargetTokenEnd(remain, 1);

			if (pool_len)
			{
				token.assign(remain.substr(0, pool_len));

				// Parse pool variable.
				if (operand->parse_target(&token, ini_namespace, scope))
				{
					LogDebugW(L"      ResourceCopyTarget: \"%ls\"\n", token.c_str());
					return pool_len;
				}
			}
		}

		size_t var_len = FindVariableTokenEnd(remain, 1);

		if (var_len)
		{
			token.assign(remain.substr(0, var_len));

			if (operand->parse_variable(&token, ini_namespace, scope))
			{
				LogDebug("      Variable: \"%S\"\n", token.c_str());
				return var_len;
			}
		}

		throw CommandListSyntaxError(L"Variable not recognized: " + wstring(remain), operand->token_pos);
	}

	const bool has_prefix = remain[0] == L'@' || remain[0] == L'#';

	// Other Tokens
	if (!has_prefix)
	{
		size_t len = FindIdentifierTokenEnd(remain, 0, OptionalChars::NONE);

		// Do not match identifiers followed by `->` (e.g. `vb0->stride`).
		if (len && len + 1 < remain.size() && remain[len] == '-' && remain[len + 1] == '>')
			len = 0;

		if (len)
		{
			token.assign(remain.substr(0, len));

			// Parse target without hyphen (e.g. `ib`, `vb0`).
			if (operand->parse_slot(&token, ini_namespace, scope))
			{
				LogDebug("      ResourceCopyTarget: \"%S\"\n", token.c_str());
				return len;
			}

			// Parse ini params (e.g. `x`, `y0`, `z128`).
			if (operand->parse_ini_param(&token, ini_namespace, scope))
			{
				LogDebug("      IniParam: \"%S\"\n", token.c_str());
				return len;
			}

			// Parse INI "ParamOverride" value getters (e.g. `TIME`, `INDEX_COUNT`).
			if (operand->parse_ini_keywords(&token, ini_namespace, scope))
			{
				LogDebug("      IniKeyword: \"%S\"\n", token.c_str());
				return len;
			}

			// Parse special float (e.g. `inf`, `NaN`). Hyphen before `inf` is handled by operator.
			if (operand->parse_float(remain, ini_namespace, scope, len))
			{
				token.assign(remain.substr(0, len));
				LogDebug("      Float: \"%S\"\n", token.c_str());
				return len;
			}

			// Parse scissor (e.g. `scissor0_top`).
			if (operand->parse_scissor(&token, ini_namespace, scope))
			{
				LogDebug("      Scissor: \"%S\"\n", token.c_str());
				return len;
			}
		}
	}

	// More loose match with hyphens, brackets and UTF-8.
	// Allows strings like `Pool\path like\namespace\chars_UTF-8[$index]->Call($PoolFoo[$index], 1)`.
	size_t len_target = FindResourceCopyTargetTokenEnd(remain, has_prefix ? 1 : 0);
	if (len_target)
	{
		token.assign(remain.substr(0, len_target));

		// Parse custom resource, pool or other target (e.g. `ResourceFoo`, `PoolFoo`, `cs-cb0`, `ib`).
		if (operand->parse_target(&token, ini_namespace, scope))
		{
			LogDebugW(L"      ResourceCopyTarget: \"%ls\"\n", token.c_str());
			return len_target;
		}

		// Parse Filter section value getters (e.g. `FilterA`).
		if (operand->parse_resource_filter(&token, ini_namespace, scope))
		{
			LogDebug("      Filter: \"%S\"\n", token.c_str());
			return len_target;
		}

		// Must be attempted after target, otherwise it'll win over slots (e.g. `vs` over `vs-cb0`).
		if (!has_prefix)
		{
			// Parse shader (e.g. `vs`, `cs`).
			if (operand->parse_shader(&token, ini_namespace, scope))
			{
				LogDebug("      Shader: \"%S\"\n", token.c_str());
				return len_target;
			}
		}
	}

	// Operand parsing failed.
	throw CommandListSyntaxError(L"Unrecognised identifier: " + token, operand->token_pos);
}

static void tokenise(const wstring* expression, CommandListSyntaxTree* tree, const wstring* ini_namespace, CommandListScope* scope, uint32_t* operator_mask)
{
	const wstring& expr = *expression;

	wstring token;
	size_t pos = 0;
	bool last_was_operand = false;

	LogDebug("    Tokenising \"%S\"\n", expr.c_str());

	while (true)
	{
		// Skip whitespace:
		pos = expr.find_first_not_of(L" \t", pos);
		if (pos == wstring::npos)
			return;

		size_t friendly_pos = pos;

		// A suffix view of `expr` is still null-terminated,
		// which the wcstof fallback in ParseFloatToken relies on.
		std::wstring_view remain = std::wstring_view(expr).substr(pos);

		// Operators:
		if (std::wstring_view op = lex_operator(remain); !op.empty())
		{
			*operator_mask |= GetOperatorMask(op.data(), op.size());

			LogDebug("      Operator: \"%S\"\n", op.data());

			tree->tokens.emplace_back(make_shared<CommandListOperatorToken>(friendly_pos, wstring(op)));

			pos += op.size();
			last_was_operand = false;
			continue;
		}

		// Functions:
		if (std::wstring_view fn = lex_function(remain); !fn.empty())
		{
			*operator_mask |= OP_UNARY;

			LogDebug("      Function: \"%S\"\n", fn.data());

			tree->tokens.emplace_back(make_shared<CommandListOperatorToken>(friendly_pos, wstring(fn)));

			pos += fn.size();
			last_was_operand = false;
			continue;
		}

		auto operand = make_shared<CommandListOperand>(friendly_pos, token);

		pos += lex_operand(remain, operand.get(), token, ini_namespace, scope);

		tree->tokens.emplace_back(std::move(operand));

		if (last_was_operand)
		{
			throw CommandListSyntaxError(L"Unexpected identifier", friendly_pos);
		}

		last_was_operand = true;
	}
}

static void group_parenthesis(CommandListSyntaxTree* tree)
{
	CommandListSyntaxTree::Tokens::iterator i;
	CommandListOperatorToken* rbracket, * lbracket;

	for (i = tree->tokens.begin(); i != tree->tokens.end(); ++i) {
		rbracket = dynamic_cast<CommandListOperatorToken*>(i->get());

		if (!rbracket || rbracket->token != L")")
			continue;

		auto l = i;
		bool grouped = false;

		while (l != tree->tokens.begin()) {
			--l;

			lbracket = dynamic_cast<CommandListOperatorToken*>(l->get());

			if (lbracket && lbracket->token == L"(") {
				auto inner = std::make_shared<CommandListSyntaxTree>(lbracket->token_pos);

				// Everything strictly between '(' and ')'.
				inner->tokens.assign(std::next(l), i);

				// Erase '(' through ')'.
				i = tree->tokens.erase(l, std::next(i));

				// Replace them with the grouped tree.
				i = tree->tokens.insert(i, std::move(inner));

				grouped = true;
				break;
			}
		}

		if (!grouped)
			throw CommandListSyntaxError(L"Unmatched )", rbracket->token_pos);
	}

	for (i = tree->tokens.begin(); i != tree->tokens.end(); ++i) {
		lbracket = dynamic_cast<CommandListOperatorToken*>(i->get());

		if (lbracket && lbracket->token == L"(")
			throw CommandListSyntaxError(L"Unmatched (", lbracket->token_pos);
	}
}


#pragma region OperatorTokenization

// Expression operator definitions:
#define DEFINE_OPERATOR(name, operator_pattern, fn) \
class name##T : public CommandListOperator { \
public: \
	name##T( \
			std::shared_ptr<CommandListToken> lhs, \
			CommandListOperatorToken &t, \
			std::shared_ptr<CommandListToken> rhs \
		) : CommandListOperator(lhs, t, rhs) \
	{} \
	static const wchar_t* pattern() { return L##operator_pattern; } \
	float evaluate(float lhs, float rhs) override { return (float)(fn); } \
}; \
static CommandListOperatorFactory<name##T> name;

// Highest level of precedence, allows for negative numbers
DEFINE_OPERATOR(unary_not_operator,     "!",  (!rhs));
DEFINE_OPERATOR(bitwise_not_operator,   "~",  (~(int32_t)rhs));
DEFINE_OPERATOR(unary_plus_operator,    "+",  (+rhs));
DEFINE_OPERATOR(unary_negate_operator,  "-",  (-rhs));

// Functions
DEFINE_OPERATOR(countbits_operator,     "countbits", popcount((uint32_t)rhs));

DEFINE_OPERATOR(sin_operator,           "sin",       sin(rhs));
DEFINE_OPERATOR(cos_operator,           "cos",       cos(rhs));
DEFINE_OPERATOR(tan_operator,           "tan",       tan(rhs));
DEFINE_OPERATOR(asin_operator,          "asin",      asin(rhs));
DEFINE_OPERATOR(acos_operator,          "acos",      acos(rhs));
DEFINE_OPERATOR(atan_operator,          "atan",      atan(rhs));

DEFINE_OPERATOR(abs_operator,           "abs",       abs(rhs));
DEFINE_OPERATOR(sign_operator,          "sign",      (rhs > 0) - (rhs < 0));
DEFINE_OPERATOR(ceil_operator,          "ceil",      ceil(rhs));
DEFINE_OPERATOR(floor_operator,         "floor",     floor(rhs));
DEFINE_OPERATOR(trunc_operator,         "trunc",     trunc(rhs));
DEFINE_OPERATOR(round_operator,         "round",     round(rhs));
DEFINE_OPERATOR(frac_operator,          "frac",      rhs - floor(rhs));

DEFINE_OPERATOR(sqrt_operator,          "sqrt",      sqrt(rhs));
DEFINE_OPERATOR(rsqrt_operator,         "rsqrt",     1.0 / sqrt(rhs));

DEFINE_OPERATOR(exp_operator,           "exp",       exp(rhs));
DEFINE_OPERATOR(exp2_operator,          "exp2",      exp2(rhs));
DEFINE_OPERATOR(log_operator,           "log",       log(rhs));
DEFINE_OPERATOR(log2_operator,          "log2",      log2(rhs));

DEFINE_OPERATOR(saturate_operator,      "saturate",  std::max(0.0f, std::min(rhs, 1.0f)));

DEFINE_OPERATOR(random_operator,        "random",    random(rhs));

// High level of precedence, right-associative. Lower than unary operators, so
// that 4**-2 works for square root
DEFINE_OPERATOR(exponent_operator,      "**", (pow(lhs, rhs)));

DEFINE_OPERATOR(multiplication_operator,"*",  (lhs * rhs));
DEFINE_OPERATOR(division_operator,      "/",  (lhs / rhs));
DEFINE_OPERATOR(floor_division_operator,"//", (floor(lhs / rhs)));
DEFINE_OPERATOR(modulus_operator,       "%",  (fmod(lhs, rhs)));

DEFINE_OPERATOR(addition_operator,      "+",  (lhs + rhs));
DEFINE_OPERATOR(subtraction_operator,   "-",  (lhs - rhs));

DEFINE_OPERATOR(left_shift_operator,    "<<", ((int32_t)lhs << (int32_t)rhs));
DEFINE_OPERATOR(right_shift_operator,   ">>", ((int32_t)lhs >> (int32_t)rhs));

DEFINE_OPERATOR(less_operator,          "<",  (lhs < rhs));
DEFINE_OPERATOR(less_equal_operator,    "<=", (lhs <= rhs));
DEFINE_OPERATOR(greater_operator,       ">",  (lhs > rhs));
DEFINE_OPERATOR(greater_equal_operator, ">=", (lhs >= rhs));

// The triple equals operator tests for binary equivalence - in particular,
// this allows us to test for negative zero, used in texture filtering to
// signify that nothing is bound to a given slot. Negative zero cannot be
// tested for using the regular equals operator, since -0.0 == +0.0. This
// operator could also test for specific cases of NAN (though, without the
// vs2015 toolchain "nan" won't parse as such).
DEFINE_OPERATOR(equality_operator,      "==", (lhs == rhs));
DEFINE_OPERATOR(inequality_operator,    "!=", (lhs != rhs));
DEFINE_OPERATOR(identical_operator,     "===",(*(uint32_t*)&lhs == *(uint32_t*)&rhs));
DEFINE_OPERATOR(not_identical_operator, "!==",(*(uint32_t*)&lhs != *(uint32_t*)&rhs));

DEFINE_OPERATOR(bitwise_and_operator,   "&",  ((int32_t)lhs& (int32_t)rhs));
DEFINE_OPERATOR(bitwise_xor_operator,   "^",  ((int32_t)lhs ^ (int32_t)rhs));
DEFINE_OPERATOR(bitwise_or_operator,    "|",  ((int32_t)lhs | (int32_t)rhs));

DEFINE_OPERATOR(and_operator,           "&&", (lhs && rhs));

DEFINE_OPERATOR(or_operator,            "||", (lhs || rhs));

// TODO: Ternary if operator

static CommandListOperatorFactoryBase *const unary_operators[] = {
	&unary_not_operator,
	&bitwise_not_operator,
	&unary_negate_operator,
	&unary_plus_operator,

	&countbits_operator,

	&sin_operator,
	&cos_operator,
	&tan_operator,
	&asin_operator,
	&acos_operator,
	&atan_operator,

	&abs_operator,
	&sign_operator,
	&ceil_operator,
	&floor_operator,
	&trunc_operator,
	&round_operator,
	&frac_operator,

	&sqrt_operator,
	&rsqrt_operator,

	&exp_operator,
	&exp2_operator,
	&log_operator,
	&log2_operator,

	&saturate_operator,

	&random_operator,
};
static CommandListOperatorFactoryBase *const exponent_operators[] = {
	&exponent_operator,
};
static CommandListOperatorFactoryBase *const multi_division_operators[] = {
	&multiplication_operator,
	&division_operator,
	&floor_division_operator,
	&modulus_operator,
};
static CommandListOperatorFactoryBase *const add_subtract_operators[] = {
	&addition_operator,
	&subtraction_operator,
};
static CommandListOperatorFactoryBase *const shift_operators[] = {
	&left_shift_operator,
	&right_shift_operator,
};
static CommandListOperatorFactoryBase *const relational_operators[] = {
	&less_operator,
	&less_equal_operator,
	&greater_operator,
	&greater_equal_operator,
};
static CommandListOperatorFactoryBase *const equality_operators[] = {
	&equality_operator,
	&inequality_operator,
	&identical_operator,
	&not_identical_operator,
};
static CommandListOperatorFactoryBase *const bitwise_and_operators[] = {
	&bitwise_and_operator,
};
static CommandListOperatorFactoryBase *const bitwise_xor_operators[] = {
	&bitwise_xor_operator,
};
static CommandListOperatorFactoryBase *const bitwise_or_operators[] = {
	&bitwise_or_operator,
};
static CommandListOperatorFactoryBase *const and_operators[] = {
	&and_operator,
};
static CommandListOperatorFactoryBase *const or_operators[] = {
	&or_operator,
};

static CommandListSyntaxTree::Tokens::iterator transform_operators_token(
		CommandListSyntaxTree *tree,
		CommandListSyntaxTree::Tokens::iterator i,
		CommandListOperatorFactoryBase *const *factories, int num_factories,
		bool unary)
{
	std::shared_ptr<CommandListOperatorToken> token;
	std::shared_ptr<CommandListOperator> op;
	std::shared_ptr<CommandListOperandBase> lhs;
	std::shared_ptr<CommandListOperandBase> rhs;
	int f;

	token = dynamic_pointer_cast<CommandListOperatorToken>(*i);
	if (!token)
		return i;

	for (f = 0; f < num_factories; f++) {
		if (token->token.compare(factories[f]->pattern()))
			continue;

		lhs = nullptr;
		rhs = nullptr;
		if (i > tree->tokens.begin())
			lhs = dynamic_pointer_cast<CommandListOperandBase>(*(i-1));
		if (i < tree->tokens.end() - 1)
			rhs = dynamic_pointer_cast<CommandListOperandBase>(*(i+1));

		if (unary) {
			// It is particularly important that we check that the
			// LHS is *not* an operand so the unary +/- operators
			// don't trump the binary addition/subtraction operators:
			if (rhs && !lhs) {
				op = factories[f]->create(nullptr, *token, *(i+1));
				i = tree->tokens.erase(i, i+2);
				i = tree->tokens.insert(i, std::move(op));
				break;
			}
		} else {
			if (lhs && rhs) {
				op = factories[f]->create(*(i-1), *token, *(i+1));
				i = tree->tokens.erase(i-1, i+2);
				i = tree->tokens.insert(i, std::move(op));
				break;
			}
		}
	}

	return i;
}

// Transforms operator tokens in the syntax tree into actual operators
static void transform_operators_visit(CommandListSyntaxTree *tree,
		CommandListOperatorFactoryBase *const *factories, int num_factories,
		bool right_associative, bool unary)
{
	CommandListSyntaxTree::Tokens::iterator i;
	CommandListSyntaxTree::Tokens::reverse_iterator rit;

	if (!tree)
		return;

	if (tree->tokens.empty())
		throw CommandListSyntaxError(L"Expression inside parentheses must not be empty", 0);

	if (right_associative) {
		if (unary) {
			// Start at the second from the right
			for (rit = tree->tokens.rbegin() + 1; rit != tree->tokens.rend(); rit++) {
				// C++ gotcha: reverse_iterator::base() points to the *next* element
				i = transform_operators_token(tree, rit.base() - 1, factories, num_factories, unary);
				rit = std::reverse_iterator<CommandListSyntaxTree::Tokens::iterator>(i + 1);
			}
		} else {
			for (rit = tree->tokens.rbegin() + 1; rit < tree->tokens.rend() - 1; rit++) {
				// C++ gotcha: reverse_iterator::base() points to the *next* element
				i = transform_operators_token(tree, rit.base() - 1, factories, num_factories, unary);
				rit = std::reverse_iterator<CommandListSyntaxTree::Tokens::iterator>(i + 1);
			}
		}
	} else {
		if (unary) {
			throw CommandListSyntaxError(L"FIXME: Implement left-associative unary operators", 0);
		} else {
			// Since this is binary operators, skip the first and last
			// nodes as they must be operands, and this way I don't have to
			// worry about bounds checks.
			for (i = tree->tokens.begin() + 1; i < tree->tokens.end() - 1; i++)
				i = transform_operators_token(tree, i, factories, num_factories, unary);
		}
	}
}

static void transform_operators_recursive(CommandListWalkable *tree,
		CommandListOperatorFactoryBase *const *factories, int num_factories,
		bool right_associative, bool unary)
{
	if (!tree)
		return;

	// Syntax trees contain their child nodes directly in tokens.
	if (CommandListSyntaxTree *syntax_tree = dynamic_cast<CommandListSyntaxTree *>(tree))
	{
		for (auto &token : syntax_tree->tokens)
		{
			if (CommandListWalkable *child = dynamic_cast<CommandListWalkable *>(token.get()))
				transform_operators_recursive(child, factories, num_factories, right_associative, unary);
		}

		transform_operators_visit(syntax_tree, factories, num_factories, right_associative, unary);

		return;
	}

	// Operators are also walkable, but their children are stored
	// separately as lhs_tree/rhs_tree rather than in tokens.
	if (CommandListOperator *op = dynamic_cast<CommandListOperator *>(tree))
	{
		if (op->lhs_tree)
		{
			if (CommandListWalkable *lhs = dynamic_cast<CommandListWalkable *>(op->lhs_tree.get()))
				transform_operators_recursive(lhs, factories, num_factories, right_associative, unary);
		}

		if (op->rhs_tree)
		{
			if (CommandListWalkable *rhs = dynamic_cast<CommandListWalkable *>(op->rhs_tree.get()))
				transform_operators_recursive(rhs, factories, num_factories, right_associative, unary);
		}
	}
}

#pragma endregion OperatorTokenization


#pragma endregion Tokenization


#pragma region LogSyntaxTree

// Using raw pointers here so that ::optimise() can call it with "this"
static void _log_syntax_tree(CommandListSyntaxTree *tree);
static void _log_token(CommandListToken *token)
{
	CommandListSyntaxTree *inner;
	CommandListOperator *op;
	CommandListOperatorToken *op_tok;
	CommandListOperand *operand;

	if (!token)
		return;

	// Can't use CommandListWalkable here, because it only walks over inner
	// syntax trees and this debug dumper needs to walk over everything

	inner = dynamic_cast<CommandListSyntaxTree*>(token);
	op = dynamic_cast<CommandListOperator*>(token);
	op_tok = dynamic_cast<CommandListOperatorToken*>(token);
	operand = dynamic_cast<CommandListOperand*>(token);
	if (inner) {
		_log_syntax_tree(inner);
	} else if (op) {
		LogInfoNoNL("Operator \"%S\"[ ", token->token.c_str());
		if (op->lhs_tree)
			_log_token(op->lhs_tree.get());
		else if (op->lhs)
			_log_token(dynamic_cast<CommandListToken*>(op->lhs.get()));
		if ((op->lhs_tree || op->lhs) && (op->rhs_tree || op->rhs))
			LogInfoNoNL(", ");
		if (op->rhs_tree)
			_log_token(op->rhs_tree.get());
		else if (op->rhs)
			_log_token(dynamic_cast<CommandListToken*>(op->rhs.get()));
		LogInfoNoNL(" ]");
	} else if (op_tok) {
		LogInfoNoNL("OperatorToken \"%S\"", token->token.c_str());
	} else if (operand) {
		LogInfoNoNL("Operand \"%S\"", token->token.c_str());
	} else {
		LogInfoNoNL("Token \"%S\"", token->token.c_str());
	}
}
static void _log_syntax_tree(CommandListSyntaxTree *tree)
{
	CommandListSyntaxTree::Tokens::iterator i;

	LogInfoNoNL("SyntaxTree[ ");
	for (i = tree->tokens.begin(); i != tree->tokens.end(); i++) {
		_log_token((*i).get());
		if (i != tree->tokens.end()-1)
			LogInfoNoNL(", ");
	}
	LogInfoNoNL(" ]");
}

static void log_syntax_tree(CommandListSyntaxTree *tree, const char *msg)
{
	if (!gLogDebug)
		return;

	LogInfo(msg);
	_log_syntax_tree(tree);
	LogInfo("\n");
}

template<class T>
static void log_syntax_tree(T token, const char *msg)
{
	if (!gLogDebug)
		return;

	LogInfo(msg);
	_log_token(dynamic_cast<CommandListToken*>(token.get()));
	LogInfo("\n");
}

#pragma endregion LogSyntaxTree


#pragma region CommandListExpressions

bool CommandListExpression::parse(const wstring *expression, const wstring *ini_namespace, CommandListScope *scope)
{
	CommandListSyntaxTree tree(0);

	uint32_t operator_mask = 0;

	try {
		tokenise(expression, &tree, ini_namespace, scope, &operator_mask);

		group_parenthesis(&tree);

		if (operator_mask & OP_UNARY)
			transform_operators_recursive(&tree, unary_operators, ARRAYSIZE(unary_operators), true, true);

		if (operator_mask & OP_EXPONENT)
			transform_operators_recursive(&tree, exponent_operators, ARRAYSIZE(exponent_operators), true, false);

		if (operator_mask & OP_MULTIPLICATION)
			transform_operators_recursive(&tree, multi_division_operators, ARRAYSIZE(multi_division_operators), false, false);

		if (operator_mask & OP_ADD_SUBTRACT)
			transform_operators_recursive(&tree, add_subtract_operators, ARRAYSIZE(add_subtract_operators), false, false);

		if (operator_mask & OP_SHIFT)
			transform_operators_recursive(&tree, shift_operators, ARRAYSIZE(shift_operators), false, false);

		if (operator_mask & OP_RELATIONAL)
			transform_operators_recursive(&tree, relational_operators, ARRAYSIZE(relational_operators), false, false);

		if (operator_mask & OP_EQUALITY)
			transform_operators_recursive(&tree, equality_operators, ARRAYSIZE(equality_operators), false, false);

		if (operator_mask & OP_BITWISE_AND)
			transform_operators_recursive(&tree, bitwise_and_operators, ARRAYSIZE(bitwise_and_operators), false, false);

		if (operator_mask & OP_BITWISE_XOR)
			transform_operators_recursive(&tree, bitwise_xor_operators, ARRAYSIZE(bitwise_xor_operators), false, false);

		if (operator_mask & OP_BITWISE_OR)
			transform_operators_recursive(&tree, bitwise_or_operators, ARRAYSIZE(bitwise_or_operators), false, false);

		if (operator_mask & OP_AND)
			transform_operators_recursive(&tree, and_operators, ARRAYSIZE(and_operators), false, false);

		if (operator_mask & OP_OR)
			transform_operators_recursive(&tree, or_operators, ARRAYSIZE(or_operators), false, false);

		evaluatable = tree.finalise();
		log_syntax_tree(evaluatable, "Final syntax tree:\n");
		return true;
	} catch (const CommandListSyntaxError &e) {
		LogOverlay(LOG_WARNING_MONOSPACE,
				"Syntax Error: %S\n"
				"              %*s: %S\n",
				expression->c_str(), (int)e.pos+1, "^", e.msg.c_str());
		return false;
	}
}

float CommandListExpression::evaluate(xxmi::ExecutionContext &context)
{
	return evaluate(&dynamic_cast<CommandListState&>(context));
}

float CommandListExpression::evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device)
{
	return evaluatable->evaluate(state, device);
}

bool CommandListExpression::static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device, bool evaluate_variables)
{
	return evaluatable->static_evaluate(ret, device, evaluate_variables);
}

bool CommandListExpression::optimise(xxmi::d3d11::D3D11Device *device)
{
	std::shared_ptr<CommandListEvaluatable> replacement;
	bool ret;

	if (!evaluatable) {
		LogOverlay(LOG_DIRE, "BUG: Non-evaluatable expression, please report this and provide your d3dx.ini\n");
		evaluatable = std::make_shared<CommandListOperand>(0, L"<BUG>");
		return false;
	}

	ret = evaluatable->optimise(device, &replacement);

	if (replacement)
		evaluatable = replacement;

	return ret;
}

// Finalises the syntax trees in the operator into evaluatable operands,
// thereby making this operator also evaluatable.
std::shared_ptr<CommandListEvaluatable> CommandListOperator::finalise()
{
	auto lhs_finalisable = dynamic_pointer_cast<CommandListFinalisable>(lhs_tree);
	auto rhs_finalisable = dynamic_pointer_cast<CommandListFinalisable>(rhs_tree);
	auto lhs_evaluatable = dynamic_pointer_cast<CommandListEvaluatable>(lhs_tree);
	auto rhs_evaluatable = dynamic_pointer_cast<CommandListEvaluatable>(rhs_tree);

	if (lhs || rhs) {
		LogInfo("BUG: Attempted to finalise already final operator\n");
		throw CommandListSyntaxError(L"BUG", token_pos);
	}

	if (lhs_tree) { // Binary operators only
		if (!lhs && lhs_finalisable)
			lhs = lhs_finalisable->finalise();
		if (!lhs && lhs_evaluatable)
			lhs = lhs_evaluatable;
		if (!lhs)
			throw CommandListSyntaxError(L"BUG: LHS operand invalid", token_pos);
		lhs_tree = nullptr;
	}

	if (!rhs && rhs_finalisable)
		rhs = rhs_finalisable->finalise();
	if (!rhs && rhs_evaluatable)
		rhs = rhs_evaluatable;
	if (!rhs)
		throw CommandListSyntaxError(L"BUG: RHS operand invalid", token_pos);
	rhs_tree = nullptr;

	// Can't return "this", because that is an unmanaged version of the
	// pointer which is already managed elsewhere - if we were to create a
	// new managed pointer from that, we would have undefined behaviour.
	// Instead we just return nullptr to signify that this node does not
	// need to be replaced.
	return nullptr;
}

// Recursively finalises every node in the syntax tree. If the expression is
// valid the tree should be left with a single evaluatable node, which will be
// returned to the caller so that it can replace this tree with just the node.
// Throws a syntax error if the finalised nodes are not right.
std::shared_ptr<CommandListEvaluatable> CommandListSyntaxTree::finalise()
{
	std::shared_ptr<CommandListFinalisable> finalisable;
	std::shared_ptr<CommandListEvaluatable> evaluatable;
	std::shared_ptr<CommandListToken> token;
	Tokens::iterator i;

	for (i = tokens.begin(); i != tokens.end(); i++) {
		finalisable = dynamic_pointer_cast<CommandListFinalisable>(*i);
		if (finalisable) {
			evaluatable = finalisable->finalise();
			if (evaluatable) {
				// A recursive syntax tree has been finalised
				// and we replace it with its sole evaluatable
				// contents:
				token = dynamic_pointer_cast<CommandListToken>(evaluatable);
				if (!token) {
					LogInfo("BUG: finalised token did not cast back\n");
					throw CommandListSyntaxError(L"BUG", token_pos);
				}
				i = tokens.erase(i);
				i = tokens.insert(i, std::move(token));
			}
		}
	}

	// A finalised syntax tree should be reduced to a single evaluatable
	// operator/operand, which we pass back up the stack to replace this
	// tree
	if (tokens.empty())
		throw CommandListSyntaxError(L"Empty expression", 0);

	if (tokens.size() > 1)
		throw CommandListSyntaxError(L"Unexpected", tokens[1]->token_pos);

	evaluatable = dynamic_pointer_cast<CommandListEvaluatable>(tokens[0]);
	if (!evaluatable)
		throw CommandListSyntaxError(L"Non-evaluatable", tokens[0]->token_pos);

	return evaluatable;
}

CommandListSyntaxTree::Walk CommandListSyntaxTree::walk()
{
	Walk ret;
	std::shared_ptr<CommandListWalkable> inner;
	Tokens::iterator i;

	for (i = tokens.begin(); i != tokens.end(); i++) {
		inner = dynamic_pointer_cast<CommandListWalkable>(*i);
		if (inner)
			ret.push_back(std::move(inner));
	}

	return ret;
}

float CommandListOperator::evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device)
{
	if (lhs) // Binary operator
		return evaluate(lhs->evaluate(state, device), rhs->evaluate(state, device));
	return evaluate(std::numeric_limits<float>::quiet_NaN(), rhs->evaluate(state, device));
}

bool CommandListOperator::static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device, bool evaluate_variables)
{
	float lhs_static = std::numeric_limits<float>::quiet_NaN(), rhs_static;
	bool is_static;

	is_static = rhs->static_evaluate(&rhs_static, device, evaluate_variables);
	if (lhs) // Binary operator
		is_static = lhs->static_evaluate(&lhs_static, device, evaluate_variables) && is_static;

	if (is_static) {
		if (ret)
			*ret = evaluate(lhs_static, rhs_static);
		return true;
	}

	return false;
}

bool CommandListOperator::optimise(xxmi::d3d11::D3D11Device *device, std::shared_ptr<CommandListEvaluatable> *replacement)
{
	std::shared_ptr<CommandListEvaluatable> lhs_replacement;
	std::shared_ptr<CommandListEvaluatable> rhs_replacement;
	shared_ptr<CommandListOperand> operand;
	bool making_progress = false;
	float static_val;
	wstring static_val_str;

	if (lhs)
		making_progress = lhs->optimise(device, &lhs_replacement) || making_progress;
	if (rhs)
		making_progress = rhs->optimise(device, &rhs_replacement) || making_progress;

	if (lhs_replacement)
		lhs = lhs_replacement;
	if (rhs_replacement)
		rhs = rhs_replacement;

	if (!static_evaluate(&static_val, device))
		return making_progress;

	// FIXME: Pretty print rather than dumping syntax tree
	LogInfoNoNL("Statically evaluated \"");
	_log_token(dynamic_cast<CommandListToken*>(this));
	LogInfo("\" as %f\n", static_val);
	static_val_str = std::to_wstring(static_val);

	operand = make_shared<CommandListOperand>(token_pos, static_val_str.c_str());
	operand->type = ParamOverrideType::VALUE;
	operand->val = static_val;
	*replacement = dynamic_pointer_cast<CommandListEvaluatable>(operand);
	return true;
}

#pragma endregion CommandListExpressions
