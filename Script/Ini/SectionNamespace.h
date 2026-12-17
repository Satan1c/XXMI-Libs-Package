#pragma once

#include <string>

namespace xxmi {

// "<prefix>\<namespace>\<name>": how a section is spelled inside an ini namespace.
// The prefix ("resource", "shaderoverride", ...) is the section kind the backend recognised on the name.
std::wstring NamespacedSectionName(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section);

std::wstring NamespacedSectionNameLower(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section);

}
