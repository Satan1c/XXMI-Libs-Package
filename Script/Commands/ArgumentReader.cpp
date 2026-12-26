#include "Script/Commands/ArgumentReader.h"

#include <algorithm>
#include <cwctype>

#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"

using std::wstring;

namespace xxmi {

ArgumentReader::ArgumentReader(const wchar_t* command, const wstring& input, const wchar_t* section,
		const wstring* ini_namespace, VariableScope* scope, ParseEnvironment& environment) :
	m_section(section),
	m_ini_namespace(ini_namespace),
	m_scope(scope),
	m_environment(environment),
	m_command(command),
	m_input(input),
	m_pos(0)
{
	m_environment.Debug(L"Parsing `" + wstring(m_command) + L"` arguments: \"" + m_input + L"\"\n");
}

bool ArgumentReader::PeekToken(wstring* token, const PeekMode mode)
{
	if (!m_has_peek_token || m_peek_mode != mode)
	{
		// Cache the last peeked token so PeekToken() can be called repeatedly without rescanning the input until ConsumeToken() advances the parser.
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

bool ArgumentReader::ConsumeToken()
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

bool ArgumentReader::GetToken(wstring* token, const PeekMode mode)
{
	if (!PeekToken(token, mode))
		return false;

	ConsumeToken();

	m_environment.Debug(L"  Token: '" + *token + L"'\n");

	return true;
}

bool ArgumentReader::GetFloat(float* out)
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

	m_environment.Debug(L"  Float: '" + token + L"'\n");

	return true;
}

bool ArgumentReader::GetHash(uint64_t* out)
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

	m_environment.Debug(L"  Hash: '" + token + L"'\n");

	return true;
}

bool ArgumentReader::GetVariable(ScriptVariable*& out, const bool is_source, const PeekMode mode)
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
		!find_global_variable(token, m_ini_namespace, &out))
	{
		// Without a scope this is a [Key] or [Preset] line, which has no pool lookup.
		if (!m_scope && token.find(L'[') != wstring::npos)
			SetError(L"Pool variables are not supported here: " + token, m_peek_start_pos);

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

	m_environment.Debug(L"  Variable: '" + token + L"'\n");

	return true;
}

// The lexer throws for a bracket left open, which the token reader accepts when brackets cross or sit inside quotes.
bool ArgumentReader::IsWholeTargetToken(const wstring& token, const size_t start)
{
	try {
		return FindResourceCopyTargetTokenEnd(token, start) == token.size();
	} catch (const ExpressionSyntaxError& e) {
		SetError(e.msg, m_peek_start_pos + e.pos);
		return false;
	}
}

bool ArgumentReader::GetParsedTarget(ParsedResourceTarget* out, const bool is_source, const PeekMode mode, const bool validate, const bool allow_range)
{
	wstring token;

	if (!PeekToken(&token, mode))
		return false;

	const bool has_prefix = token[0] == L'$' || token[0] == L'@' || token[0] == L'#';

	if (is_source && validate && !IsWholeTargetToken(token, has_prefix ? 1 : 0))
	{
		SetError(L"Invalid target: " + token, m_peek_start_pos);
		return false;
	}

	if (!ParseResourceTarget(token.c_str(), is_source, m_ini_namespace, m_scope, true, allow_range, m_environment, out))
	{
		SetError(L"Unknown target: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	m_environment.Debug(L"  ResourceCopyTarget: '" + token + L"'\n");

	return true;
}

bool ArgumentReader::GetParsedFilter(ParsedFilterTarget* out, const bool is_source, const PeekMode mode, const bool validate)
{
	wstring token;

	if (!PeekToken(&token, mode))
		return false;

	if (validate && !IsWholeTargetToken(token, 0))
	{
		SetError(L"Invalid filter: " + token, m_peek_start_pos);
		return false;
	}

	ParsedFilterTarget filter;

	if (!ParseFilterTarget(token.c_str(), is_source, m_ini_namespace, m_scope, m_environment, &filter))
	{
		SetError(L"Unknown filter: " + token, m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	*out = filter;

	m_environment.Debug(L"  ResourceFilterTarget: '" + token + L"'\n");

	return true;
}

bool ArgumentReader::GetSlotMatch(ParsedSlotMatch* out)
{
	SkipWhitespace();

	const size_t start = m_pos;
	core::SlotMatchError error;

	if (!ParseSlotMatchArgument(std::wstring_view(m_input).substr(start), m_ini_namespace, m_environment, *out, error))
	{
		SetError(error.message, start + error.position);
		return false;
	}

	m_has_peek_token = false;
	m_pos = m_input.size();

	m_environment.Debug(L"  SlotMatch: '" + m_input.substr(start) + L"'\n");

	return true;
}

bool ArgumentReader::GetParsedExpression(std::unique_ptr<Expression>* out)
{
	wstring token;

	if (!PeekToken(&token, PeekMode::Argument))
		return false;

	std::unique_ptr<Expression> expression = ParseCommandExpression(m_environment, token, m_ini_namespace, m_scope);

	if (!expression)
		return false;

	ConsumeToken();

	*out = std::move(expression);

	m_environment.Debug(L"  Expression: '" + token + L"'\n");

	return true;
}

bool ArgumentReader::ConsumeSeparator(const SeparatorMode separator_mode)
{
	// Consumes the separator expected between arguments.
	// The parser does not infer separator style;
	// callers specify whether arguments are whitespace- or comma-separated.
	switch (separator_mode)
	{
	case SeparatorMode::Comma:
	{
		const size_t pos = m_pos;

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
		const size_t start = m_pos;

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

bool ArgumentReader::Finished()
{
	size_t pos = m_pos;

	while (pos < m_input.size())
	{
		const wchar_t c = m_input[pos];

		if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
		{
			SetError(L"Unexpected trailing input", pos);
			return false;
		}

		pos++;
	}

	return true;
}

bool ArgumentReader::Fail(const wstring &ini_line) const
{
	const wchar_t* error = m_error.empty() ? L"Unknown syntax error" : m_error.c_str();

	wstring prefix = L"Syntax Error in `" + wstring(m_command) + L"` command: `";
	const size_t caret = std::min(prefix.size() + m_error_pos, prefix.size() + m_input.size());

	m_environment.Warn(
		prefix + m_input + L"`\n" +
		wstring(caret, L' ') + L"^ " + error + L"\n" +
		L"  [" + m_section + L"] @ [" + *m_ini_namespace + L"]\n" +
		(ini_line.empty() ? wstring() : L"  line: " + ini_line + L"\n"),
		true);

	return false;
}

bool ArgumentReader::FailWith(const wstring &error, const wstring &ini_line)
{
	SetError(error, 0);

	return Fail(ini_line);
}

void ArgumentReader::SetError(const wstring& error, const size_t pos)
{
	// Preserve the first syntax error encountered,
	// since subsequent parsing failures are typically a consequence of the original one.
	if (!m_error.empty())
		return;

	m_error = error;
	m_error_pos = pos;
}

void ArgumentReader::SkipWhitespace()
{
	while (m_pos < m_input.size())
	{
		const wchar_t c = m_input[m_pos];

		if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
			break;

		m_pos++;
	}
}

bool ArgumentReader::GetTokenInternal(size_t pos, wstring* token, size_t* token_trimmed_end_pos, PeekMode mode)
{
	// Scan until the next argument delimiter while respecting:
	//
	//   - quoted strings
	//
	//   - escaped characters (namespaces)
	//
	//   - nested [] blocks
	//
	//   - nested () blocks
	//
	// Delimiters only terminate a token when not inside any nested structure.

	// token_trimmed_end_pos receives the position immediately after the token,
	// excluding trailing whitespace but before any separator.

	while (pos < m_input.size() && iswspace(m_input[pos]))
		pos++;

	const size_t start = pos;

	int square_depth = 0;
	int paren_depth = 0;
	bool escaped = false;
	bool quoted = false;

	while (pos < m_input.size())
	{
		const wchar_t c = m_input[pos];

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

}
