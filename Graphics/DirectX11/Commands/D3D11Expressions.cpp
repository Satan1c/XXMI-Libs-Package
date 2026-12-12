#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <mutex>

#include "../../../Script/Expressions/ExpressionLexer.h"
#include "../../../Script/Expressions/ExpressionParser.h"
#include "D3D11Operands.h"

using xxmi::FindResourceCopyTargetTokenEnd;
using xxmi::FindVariableTokenEnd;
using xxmi::ParseFloatToken;
using xxmi::ParseHashToken;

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


#pragma region CommandListExpressions

// Explicit rather than self-registering, so a missing call shows up as an error instead of an empty parse.
static xxmi::OperandRegistry expression_operands;
static std::once_flag expression_operands_once;

// Set only after the fill: a throw part-way through leaves the registry unobservable.
static std::atomic<bool> expression_operands_registered;

static void report_duplicate_keywords(const xxmi::OperandRegistry &registry)
{
	for (const std::wstring &name : registry.duplicate_keywords()) {
		LogOverlayW(LOG_DIRE, L"BUG: Operand keyword registered twice: %ls\n", name.c_str());
		assert(false);
	}
}

static void fill_expression_operands()
{
	xxmi::OperandRegistry filled;

	xxmi::RegisterCoreOperands(filled);
	RegisterD3D11Operands(filled);
	report_duplicate_keywords(filled);

	expression_operands = std::move(filled);
	expression_operands_registered.store(true, std::memory_order_release);
}

void RegisterExpressionOperands()
{
	std::call_once(expression_operands_once, fill_expression_operands);
}

static bool check_operands_registered(const char *caller)
{
	if (expression_operands_registered.load(std::memory_order_acquire))
		return true;

	LogOverlay(LOG_DIRE, "ERROR: %s: expression operands not registered before parsing\n", caller);
	assert(expression_operands_registered.load(std::memory_order_acquire));
	return false;
}

static void log_syntax_error(const wstring &text, const xxmi::ExpressionParseResult &result)
{
	LogOverlay(LOG_WARNING_MONOSPACE,
			"Syntax Error: %S\n"
			"              %*s: %S\n",
			text.c_str(), (int)result.error_pos+1, "^", result.error.c_str());
}

bool CommandListExpression::parse(const wstring *expression, const wstring *ini_namespace, CommandListScope *scope)
{
	if (!check_operands_registered("CommandListExpression::parse"))
		return false;

	xxmi::OperandContext context{ini_namespace, scope};
	xxmi::ExpressionParseResult result = xxmi::ParseExpression(*expression, expression_operands, context);

	if (!result.node) {
		log_syntax_error(*expression, result);
		return false;
	}

	evaluatable = std::move(result.node);
	return true;
}

bool CommandListExpression::parse_compound(const wstring *target, const wstring *op, const wstring *rhs, const wstring *ini_namespace, CommandListScope *scope)
{
	if (!check_operands_registered("CommandListExpression::parse_compound"))
		return false;

	xxmi::OperandContext context{ini_namespace, scope};
	xxmi::ExpressionParseResult result = xxmi::ParseCompoundExpression(*target, *op, *rhs, expression_operands, context);

	if (!result.node) {
		log_syntax_error(result.error_in_target ? *target : *rhs, result);
		return false;
	}

	evaluatable = std::move(result.node);
	return true;
}

float CommandListExpression::evaluate(xxmi::ExecutionContext &context)
{
	return evaluatable->evaluate(&context);
}

float CommandListExpression::evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device)
{
	return evaluatable->evaluate(state);
}

bool CommandListExpression::static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device, bool evaluate_variables)
{
	return evaluatable->static_evaluate(ret, evaluate_variables);
}

bool CommandListExpression::optimise(xxmi::d3d11::D3D11Device *device)
{
	if (!evaluatable) {
		LogOverlay(LOG_DIRE, "BUG: Non-evaluatable expression, please report this and provide your d3dx.ini\n");
		evaluatable = std::make_shared<xxmi::ConstantNode>(0);
		return false;
	}

	return xxmi::optimise_expression(evaluatable);
}

#pragma endregion CommandListExpressions
