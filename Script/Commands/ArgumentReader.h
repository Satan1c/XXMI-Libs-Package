#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "Core/Variables/Variables.h"
#include "Common/EnumName.h"
#include "Script/Commands/TargetSpecs.h"
#include "Script/Commands/ParseEnvironment.h"

namespace xxmi {

struct ParsedResourceTarget;
struct ParsedSlotMatch;

enum class SeparatorMode
{
	Comma,
	Space,
};

// Splits the argument text of one command into tokens and reports the first syntax error with a caret under it.
class ArgumentReader
{
public:
	enum class PeekMode
	{
		// Stops at whitespace or commas. Used for individual tokens such as identifiers, variables, enums and numeric values.
		Token,
		// Stops only at commas, allowing embedded whitespace. Used for parsing expressions that may contain spaces.
		Argument,
	};

	ArgumentReader(const wchar_t* command, const std::wstring& input, const wchar_t* section,
			const std::wstring* ini_namespace, VariableScope* scope, ParseEnvironment& environment);

	bool PeekToken(std::wstring* token, PeekMode mode = PeekMode::Token);
	bool ConsumeToken();
	bool GetToken(std::wstring* token, PeekMode mode = PeekMode::Token);

	bool GetFloat(float* out);
	bool GetHash(uint64_t* out);

	// Reads a "$name" that is not locked; `out` is set even when the variable turns out to be locked.
	bool GetVariable(ScriptVariable*& out, bool is_source, PeekMode mode = PeekMode::Token);

	template<typename T>
	bool GetEnum(const EnumName_t<const wchar_t*, T>* names, T invalid, T* out);

	// Typed readers: each peeks a token, hands it to the matching parser and consumes it on success.
	bool GetParsedTarget(ParsedResourceTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true, bool allow_range = false);
	bool GetParsedFilter(ParsedFilterTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true);
	bool GetParsedExpression(std::unique_ptr<Expression>* out);
	// Takes all the remaining input: a Match expression has no argument separator of its own.
	bool GetSlotMatch(ParsedSlotMatch* out);

	bool ConsumeSeparator(SeparatorMode separator_mode);
	bool Finished();

	const std::wstring& Error() const { return m_error; }
	size_t ErrorPosition() const { return m_error_pos; }
	// ini_line names the whole line when the reader parses only part of it, as a member argument does.
	bool Fail(const std::wstring &ini_line = std::wstring()) const;

	// For an error the reader itself did not hit, such as a limit of the caller's:
	bool FailWith(const std::wstring &error, const std::wstring &ini_line);

protected:
	const wchar_t* m_section;
	const std::wstring* m_ini_namespace;
	VariableScope* m_scope;
	ParseEnvironment& m_environment;
	size_t m_peek_start_pos = 0;

	void SetError(const std::wstring& error, size_t pos);

private:
	const wchar_t* m_command;

	const std::wstring& m_input;
	size_t m_pos;

	std::wstring m_peek_token;
	size_t m_peek_end_pos = 0;
	bool m_has_peek_token = false;
	PeekMode m_peek_mode = PeekMode::Token;

	std::wstring m_error;
	size_t m_error_pos = 0;

	void SkipWhitespace();

	bool IsWholeTargetToken(const std::wstring& token, size_t start);

	// token_end_pos points to the first character after the token, before any separators or whitespace.
	bool GetTokenInternal(size_t pos, std::wstring* token, size_t* token_trimmed_end_pos = nullptr, PeekMode mode = PeekMode::Token);
};

template<typename T>
bool ArgumentReader::GetEnum(const EnumName_t<const wchar_t*, T>* names, const T invalid, T* out)
{
	std::wstring token;

	if (!PeekToken(&token))
		return false;

	bool found;

	*out = core::lookup_enum_val(names, token.c_str(), invalid, &found);

	if (!found)
	{
		SetError(L"Unknown option `" + token + L"`", m_peek_start_pos);
		return false;
	}

	ConsumeToken();

	m_environment.Debug(L"  Enum: '" + token + L"'\n");

	return true;
}

}
