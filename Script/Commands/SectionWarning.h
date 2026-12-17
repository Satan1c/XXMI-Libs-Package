#pragma once

#include <string>

#include "ParseEnvironment.h"

namespace xxmi {

// Warns with the usual "- [section] @ [namespace]" trailer.
inline void WarnAtSection(ParseEnvironment &environment, const std::wstring &message, const wchar_t *section,
		const std::wstring *ini_namespace)
{
	environment.Warn(message + L"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
}

}
