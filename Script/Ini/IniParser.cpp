#include "IniParser.h"
#include "../Expressions/IndexedIniParamText.h"

#include <istream>

namespace xxmi {

using std::wstring;
using std::wistream;

enum class DuplicateKeys {
	KeepFirst,
	KeepFirstAndWarn,
	Replace,
};

static void ParseIniSectionLine(IniSections &ini_sections, const IniParsePolicy &policy,
		wstring *wline, wstring *section,
		DuplicateKeys *duplicate_keys, bool *warn_lines_without_equals,
		IniSection **section_entry, const wstring *ini_namespace,
		const wstring *ini_path)
{
	bool allow_duplicate_sections = false;
	size_t first, last;
	bool namespaced_section = false;

	*duplicate_keys = DuplicateKeys::KeepFirstAndWarn;
	*warn_lines_without_equals = true;
	*section_entry = nullptr;

	// To match the behaviour of GetPrivateProfileString, we use up until
	// the first ] as the section name. If there is no ] character, we use
	// the rest of the line.
	last = wline->find(L']');
	if (last == wline->npos)
		last = wline->length();

	// Strip whitespace:
	first = wline->find_first_not_of(L" \t", 1);
	last = wline->find_last_not_of(L" \t", last - 1);

	// A bare "[" (or one followed only by whitespace) has no name at all:
	// the trim searches return npos / a position before the opening bracket.
	// substr(npos, ...) would throw, so diagnose instead of parsing.
	if (first == wstring::npos || last < first) {
		policy.warn(L"Empty section name: \"" + *wline + L"\"\n");
		section->clear();
		return;
	}
	*section = wline->substr(first, last - first + 1);

	// Config files aside from the main one are namespaced to reduce the
	// potential of mod conflicts. Only sections that have prefixes can be
	// namespaced, since global sections are always global, but we do allow
	// these config files to append/override values in global sections:
	if (!ini_namespace->empty()) {
		if (policy.namespace_section(section, ini_namespace, section)) {
			namespaced_section = true;
		} else {
			allow_duplicate_sections = true;
			*duplicate_keys = DuplicateKeys::Replace;
		}
	}

	// Keep the first definition of a duplicate section to match GetPrivateProfileString.
	const std::pair<IniSections::iterator, bool> result = ini_sections.emplace(*section, IniSection{});

	if (!result.second && !allow_duplicate_sections) {
		policy.warn(L"Duplicate section found\n - [" + *section + L"]\n");
		section->clear();
		return;
	}

	IniSection* entry = &result.first->second;
	*section_entry = entry;

	// Record the namespace so we can use it later when looking up any
	// referenced sections. Only for namespaced sections, not global
	// sections:
	if (namespaced_section) {
		entry->ini_namespace = *ini_namespace;
		if (*ini_path != *ini_namespace)
			entry->ini_path = *ini_path;
	}

	// Sections that utilise a command list are allowed to have duplicate
	// keys, while other sections are not. The command list parser will
	// still check for duplicate keys that are not part of the command list.
	if (policy.is_command_list_section(section->c_str())) {
		if (*duplicate_keys == DuplicateKeys::KeepFirstAndWarn)
			*duplicate_keys = DuplicateKeys::KeepFirst;
	} else if (!policy.is_regular_section(section->c_str())) {
		policy.warn(L"Unknown section type\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
	}

	if (policy.allow_lines_without_equals(section->c_str()))
		*warn_lines_without_equals = false;
}

static void ParseIniKeyValLine(const IniParsePolicy &policy, wstring *wline, const wstring *section,
		const DuplicateKeys duplicate_keys, const bool warn_lines_without_equals,
		IniSection *section_entry, const wstring *ini_namespace)
{
	size_t first, last, delim;
	wstring key, val;
	bool inserted;

	if (section->empty() || section_entry == nullptr) {
		policy.warn(L"Entry outside of section: " + *wline + L"\n - [" + *ini_namespace + L"]\n");
		return;
	}

	// Key / Val pair
	delim = wline->find(L"=");
	if (wline->find(L'[') < delim && policy.is_command_list_section(section->c_str()))
		delim = FindIndexedIniParamAssignmentDelimiter(*wline, delim);

	if (delim != wline->npos) {
		// Strip whitespace around delimiter:
		last = wline->find_last_not_of(L" \t", delim - 1);
		key = wline->substr(0, last + 1);
		first = wline->find_first_not_of(L" \t", delim + 1);

		if (first != wline->npos)
			val = wline->substr(first);
		else {
			policy.warn(L"No value found for: \"" + *wline + L"\"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			return;
		}

		if (duplicate_keys == DuplicateKeys::Replace) {
			// Recursively loaded config files are permitted to
			// override values from the main d3dx.ini:
			section_entry->kv_map[key] = val;
		} else {
			// Only the first item with a given key is inserted to
			// match the behaviour of GetPrivateProfileString for
			// duplicate keys within a single section:
			inserted = section_entry->kv_map.emplace(key, val).second;

			if (duplicate_keys == DuplicateKeys::KeepFirstAndWarn && !inserted && !policy.allow_duplicate_key(section->c_str(), key.c_str())) {
				policy.warn(L"Duplicate key found: " + key + L"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			}
		}
	} else {
		// No = on line, don't store in key lookup maps to
		// match the behaviour of GetPrivateProfileString, but
		// we will store it in the section vector structure for the
		// profile parser to process.
		if (warn_lines_without_equals) {
			policy.warn(L"Malformed line: \"" + *wline + L"\"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			return;
		}
	}

	section_entry->kv_vec.emplace_back(key, val, *wline, *ini_namespace);
}

void ParseIniStream(IniSections &sections, wistream &stream, const wstring *source_namespace,
		const IniParsePolicy &policy)
{
	wstring wline, section;
	IniSection *section_entry = nullptr;

	DuplicateKeys duplicate_keys = DuplicateKeys::KeepFirstAndWarn;
	bool warn_lines_without_equals = true;
	wstring ini_namespace = source_namespace ? *source_namespace : L"";
	const wstring ini_path = ini_namespace;
	bool preamble = true;

	while (std::getline(stream, wline)) {
		// Strip preceding and trailing whitespace:
		const auto first = wline.find_first_not_of(L" \t");
		const auto last = wline.find_last_not_of(L" \t");

		if (first == wline.npos)
			continue;

		wline = wline.substr(first, last - first + 1);

		// A semicolon starts a comment only at the beginning of the trimmed line.
		if (wline[0] == L';')
			continue;

		// Section?
		if (wline[0] == L'[') {
			preamble = false;
			ParseIniSectionLine(sections, policy, &wline, &section, &duplicate_keys,
					    &warn_lines_without_equals,
					    &section_entry, &ini_namespace,
					    &ini_path);
			continue;
		}

		if (preamble) {
			if (!policy.parse_preamble(&wline, &ini_namespace))
				return;
			continue;
		}

		ParseIniKeyValLine(policy, &wline, &section, duplicate_keys,
				   warn_lines_without_equals, section_entry,
				   &ini_namespace);
	}
}

}
