#pragma once

#include <string>

#include "../Ini/SectionNamespace.h"
#include "ParseEnvironment.h"

namespace xxmi {

// Calls lookup with the name spelled inside the ini namespace, then with the name as written,
// and returns the first result that is not null; matched_key, when given, receives the name that found it.
template <typename Lookup>
auto FindBySectionName(ParseEnvironment &environment, const std::wstring &name, const std::wstring *ini_namespace,
		std::wstring *matched_key, Lookup lookup) -> decltype(lookup(name))
{
	const wchar_t *prefix = ini_namespace ? environment.SectionPrefix(name) : nullptr;

	if (prefix) {
		std::wstring namespaced = NamespacedSectionNameLower(prefix, *ini_namespace, name);
		if (auto found = lookup(namespaced)) {
			if (matched_key)
				*matched_key = namespaced;
			return found;
		}
	}

	auto found = lookup(name);
	if (found && matched_key)
		*matched_key = name;
	return found;
}

}
