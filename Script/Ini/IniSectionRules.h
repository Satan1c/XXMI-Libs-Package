#pragma once

#include "IniDocument.h"

namespace xxmi {

bool IsCommandListSection(const wchar_t *section);
bool IsRegularSection(const wchar_t *section);
bool DoesSectionAllowLinesWithoutEquals(const wchar_t *section);
bool whitelisted_duplicate_key(const wchar_t *section, const wchar_t *key);
const wchar_t *SectionPrefix(const wchar_t *section);

IniSections::iterator prefix_upper_bound(IniSections &sections, const std::wstring &prefix);
bool get_namespaced_section_name(const std::wstring *section, const std::wstring *ini_namespace, std::wstring *ret);
bool get_namespaced_section_name_lower(const std::wstring *section, const std::wstring *ini_namespace, std::wstring *ret);
bool get_namespaced_section_path(const IniSections *sections, const wchar_t *section, std::wstring *ret);
size_t get_section_namespace_endpos(const IniSections &sections, const wchar_t *section);

bool ParseIniPreamble(std::wstring *line, std::wstring *ini_namespace,
		bool (*check_condition)(std::wstring *, const std::wstring *),
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));

}
