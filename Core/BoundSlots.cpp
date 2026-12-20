// Core/BindHazardBarrier.cpp
#include "Core/BoundSlots.h"
#include <cwchar>

namespace xxmi {

bool IsBindHazardBarrier(const wchar_t *key, const std::wstring &line)
{
	static constexpr const wchar_t *const flow_control_prefixes[] = { L"if ", L"elif ", L"else if " };

	for (const wchar_t *prefix : flow_control_prefixes) {
		if (!line.compare(0, wcslen(prefix), prefix))
			return true;
	}

	if (line == L"else" || line == L"endif")
		return true;

	// These run other command lists, whose binds are not followed.
	return !wcscmp(key, L"run") || !wcscmp(key, L"checktextureoverride");
}

}
