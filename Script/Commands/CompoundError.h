#pragma once

#include <string>

#include "ParseEnvironment.h"

namespace xxmi {

// A compound line never falls through to the plain parsers,
// which would stay silent about a target they cannot resolve.
inline bool ReportCompoundError(ParseEnvironment &environment, const wchar_t *reason, const std::wstring &line,
		const wchar_t *section, const std::wstring *ini_namespace)
{
	environment.Warn(std::wstring(reason) + L": \"" + line + L"\"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
	return false;
}

}
