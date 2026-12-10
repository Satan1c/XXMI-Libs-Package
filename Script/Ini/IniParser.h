#pragma once

#include <iosfwd>

#include "IniDocument.h"

namespace xxmi {

// The host supplies section conventions and diagnostics for the INI dialect.
struct IniParsePolicy {
	bool (*namespace_section)(const std::wstring *, const std::wstring *, std::wstring *);
	bool (*is_command_list_section)(const wchar_t *);
	bool (*is_regular_section)(const wchar_t *);
	bool (*allow_lines_without_equals)(const wchar_t *);
	bool (*allow_duplicate_key)(const wchar_t *, const wchar_t *);
	bool (*parse_preamble)(std::wstring *, std::wstring *);
	void (*warn)(const std::wstring &);
};

void ParseIniStream(IniSections &sections, std::wistream &stream, const std::wstring *source_namespace,
		const IniParsePolicy &policy);

}
