#include "Script/Ini/IniDocument.h"
#include "Script/Expressions/ExpressionLexer.h"
#include <istream>
#include <cwchar>
#include <iterator>
#include <set>
#include <stdexcept>
#include <algorithm>
#include <cwctype>

namespace xxmi {

using std::wstring;
using std::wistream;

namespace {

enum class DuplicateKeys {
	KeepFirst,
	KeepFirstAndWarn,
	Replace,
};

}

static void ParseIniSectionLine(IniSections &ini_sections, const IniParsePolicy &policy,
		wstring *wline, wstring *section,
		DuplicateKeys *duplicate_keys, bool *warn_lines_without_equals,
		IniSection **section_entry, const wstring *ini_namespace,
		const wstring *ini_path, std::set<wstring> *deprecated_names)
{
	bool allow_duplicate_sections = false;
	bool namespaced_section = false;

	*duplicate_keys = DuplicateKeys::KeepFirstAndWarn;
	*warn_lines_without_equals = true;
	*section_entry = nullptr;

	// To match the behaviour of GetPrivateProfileString, we use up until the first ] as the section name.
	// If there is no ] character, we use the rest of the line.
	size_t last = wline->find(L']');
	if (last == std::wstring::npos)
		last = wline->length();

	// Strip whitespace:
	const size_t first = wline->find_first_not_of(L" \t", 1);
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

	if (wstring name; policy.get_deprecated_name(section->c_str(), nullptr, &name)) {
		deprecated_names->insert(std::move(name));
		return;
	}

	// Config files aside from the main one are namespaced to reduce the potential of mod conflicts.
	// Only sections that have prefixes can be namespaced, since global sections are always global,
	// but we do allow these config files to append/override values in global sections:
	if (!ini_namespace->empty()) {
		if (policy.namespace_section(section, ini_namespace, section)) {
			namespaced_section = true;
		} else {
			allow_duplicate_sections = true;
			*duplicate_keys = DuplicateKeys::Replace;
		}
	}

	// Keep the first definition of a duplicate section to match GetPrivateProfileString.
	const auto [pos, inserted] = ini_sections.emplace(*section, IniSection{});

	if (!inserted && !allow_duplicate_sections) {
		policy.warn(L"Duplicate section found\n - [" + *section + L"]\n");
		section->clear();
		return;
	}

	IniSection* entry = &pos->second;
	*section_entry = entry;

	// Record the namespace so we can use it later when looking up any referenced sections.
	// Only for namespaced sections, not global sections:
	if (namespaced_section) {
		entry->ini_namespace = *ini_namespace;
		if (*ini_path != *ini_namespace)
			entry->ini_path = *ini_path;
	}

	// Sections that utilise a command list are allowed to have duplicate keys, while other sections are not.
	// The command list parser will still check for duplicate keys that are not part of the command list.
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
		IniSection *section_entry, const wstring *ini_namespace, std::set<wstring> *deprecated_names)
{
	wstring key, val;

	// Only a deprecated section has a name without an entry:
	if (!section->empty() && section_entry == nullptr)
		return;

	if (section->empty()) {
		policy.warn(L"Entry outside of section: " + *wline + L"\n - [" + *ini_namespace + L"]\n");
		return;
	}

	// Key / Val pair
	size_t delim = wline->find(L"=");
	if (wline->find(L'[') < delim && policy.is_command_list_section(section->c_str()))
		delim = FindIndexedIniParamAssignmentDelimiter(*wline, delim);

	if (delim != std::wstring::npos) {
		// Strip whitespace around delimiter:
		const size_t last = wline->find_last_not_of(L" \t", delim - 1);
		key = wline->substr(0, last + 1);

		if (wstring name; policy.get_deprecated_name(section->c_str(), key.c_str(), &name)) {
			deprecated_names->insert(std::move(name));
			return;
		}

		const size_t first = wline->find_first_not_of(L" \t", delim + 1);

		if (first != std::wstring::npos)
			val = wline->substr(first);
		else {
			policy.warn(L"No value found for: \"" + *wline + L"\"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			return;
		}

		if (duplicate_keys == DuplicateKeys::Replace) {
			// Recursively loaded config files are permitted to override values from the main d3dx.ini:
			section_entry->kv_map[key] = val;
		} else {
			// Only the first item with a given key is inserted to match the behaviour of GetPrivateProfileString for duplicate keys within a single section:
			const bool inserted = section_entry->kv_map.emplace(key, val).second;

			if (duplicate_keys == DuplicateKeys::KeepFirstAndWarn && !inserted && !policy.allow_duplicate_key(section->c_str(), key.c_str())) {
				policy.warn(L"Duplicate key found: " + key + L"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			}
		}
	} else {
		// No = on line, don't store in key lookup maps to match the behaviour of GetPrivateProfileString,
		// but we will store it in the section vector structure for the profile parser to process.
		if (warn_lines_without_equals) {
			policy.warn(L"Malformed line: \"" + *wline + L"\"\n - [" + *section + L"] @ [" + *ini_namespace + L"]\n");
			return;
		}
	}

	section_entry->kv_vec.emplace_back(std::move(key), std::move(val), *wline, *ini_namespace);
}

static void LogDeprecatedNames(const IniParsePolicy &policy, const std::set<wstring> &names, const wstring &ini_path)
{
	if (names.empty())
		return;

	wstring list;
	for (const wstring &name : names)
		list += (list.empty() ? L"" : L", ") + name;

	policy.log_info(L"Ignored deprecated lines: " + list + L" @ [" + ini_path + L"]\n");
}

void ParseIniStream(IniSections &sections, wistream &stream, const wstring *source_namespace,
		const IniParsePolicy &policy)
{
	wstring wline, section;
	IniSection *section_entry = nullptr;

	auto duplicate_keys = DuplicateKeys::KeepFirstAndWarn;
	bool warn_lines_without_equals = true;
	wstring ini_namespace = source_namespace ? *source_namespace : L"";
	const wstring ini_path = ini_namespace;
	std::set<wstring> deprecated_names;
	bool preamble = true;

	while (std::getline(stream, wline)) {
		// Strip preceding and trailing whitespace:
		const auto first = wline.find_first_not_of(L" \t");
		const auto last = wline.find_last_not_of(L" \t");

		if (first == std::wstring::npos)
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
					    &ini_path, &deprecated_names);
			continue;
		}

		if (preamble) {
			if (!policy.parse_preamble(&wline, &ini_namespace))
				return;
			continue;
		}

		ParseIniKeyValLine(policy, &wline, &section, duplicate_keys,
				   warn_lines_without_equals, section_entry,
				   &ini_namespace, &deprecated_names);
	}

	LogDeprecatedNames(policy, deprecated_names, ini_path);
}

}

namespace xxmi {

using std::wstring;

static int compare_nocase(const wchar_t *a, const wchar_t *b)
{
#ifdef _WIN32
	return _wcsicmp(a, b);
#else
	return wcscasecmp(a, b);
#endif
}

static int compare_nocase(const wchar_t *a, const wchar_t *b, const size_t n)
{
#ifdef _WIN32
	return _wcsnicmp(a, b, n);
#else
	return wcsncasecmp(a, b, n);
#endif
}

// List all the section prefixes which may contain a command list here and whether they are a prefix or an exact match.
// Listing a section here will not automatically treat it as a command list
// (call ParseCommandList on it to do that), but will mean that it will not be checked for duplicate keys
// (since it is legal for a command list to contain duplicate keys).
//
// Keys within these sections that are not part of the command list must be explicitly whitelisted,
// and these keys will be checked for duplicates by ParseCommandList.
//
// ParseCommandList will terminate the program if it is called on a section not listed here to make sure we never forget to update this.
struct Section {
	const wchar_t *section;
	bool prefix;
};
static const Section CommandListSections[] = {
	{L"TextureOverride", true},
	{L"CommandList", true},
	{L"Constants", false},
	{L"Present", false},
	{L"ShaderOverride", true},
	{L"CustomShader", true},
	{L"ShaderRegex", true},
	{L"BuiltInCommandList", true},
	{L"BuiltInCustomShader", true},
	{L"ClearRenderTargetView", false},
	{L"ClearDepthStencilView", false},
	{L"ClearUnorderedAccessViewUint", false},
	{L"ClearUnorderedAccessViewFloat", false},
};

// List all remaining sections,
// so we can verify that every section listed in the d3dx.ini is valid and warn about any typos.
// As above, the boolean value indicates that this is a prefix, false if it is an exact match.
// No need to list a section in both lists - put it above if it is a command list section,
// and in this list if it is not:
static const Section RegularSections[] = {
	{L"Pool", true},
	{L"Resource", true},
	{L"Filter", true},
	{L"Sound", true},
	{L"Key", true},
	{L"Include", true}, // Prefix so that it may be namespaced to allow included files to include more files with relative paths
	{L"Preset", true},
	{L"Hunting", false},
	{L"Logging", false},
	{L"System", false},
	{L"Input", false},
	{L"Device", false},
	{L"Rendering", false},
	{L"Loader", false},
};

// List of sections that will not trigger a warning if they contain a line without an equals sign.
// All command lists are also permitted this privilege to allow for cleaner flow control syntax (if/else/endif)
static const Section AllowLinesWithoutEquals[] = {
	{L"ShaderRegex", true},
};

// Sections whose duplicate keys are allowed.
// A prefix entry matches any section whose name starts with the prefix
// (the original if-chain matched any section starting with "key",
// which also covered namespaced forms);
// an exact entry matches the whole section name.
// Keys are compared case-insensitively;
// a null key list allows any duplicate key.
struct DuplicateKeyWhitelist {
	const wchar_t *section;
	bool exact;
	const wchar_t *keys[4]; // NULL-terminated
};

static const DuplicateKeyWhitelist duplicate_key_whitelist[] = {
	{ L"key", false, { L"key", L"back", nullptr } },
	{ L"include", false, { nullptr } },
};

bool whitelisted_duplicate_key(const wchar_t *section, const wchar_t *key)
{
	for (const auto &entry : duplicate_key_whitelist) {
		const bool section_matches = entry.exact
			? !compare_nocase(section, entry.section)
			: !compare_nocase(section, entry.section, wcslen(entry.section));
		if (!section_matches)
			continue;

		if (!entry.keys[0])
			return true;
		for (int i = 0; entry.keys[i]; i++) {
			if (!compare_nocase(key, entry.keys[i]))
				return true;
		}
	}

	return false;
}

static bool SectionInList(const wchar_t *section, const Section section_list[], const size_t list_size)
{
	size_t len;
	size_t i;

	for (i = 0; i < list_size; i++) {
		if (section_list[i].prefix) {
			len = wcslen(section_list[i].section);
			if (!compare_nocase(section, section_list[i].section, len))
				return true;
		} else {
			if (!compare_nocase(section, section_list[i].section))
				return true;
		}
	}

	return false;
}

bool IsCommandListSection(const wchar_t *section)
{
	return SectionInList(section, CommandListSections, std::size(CommandListSections));
}

bool IsRegularSection(const wchar_t *section)
{
	return SectionInList(section, RegularSections, std::size(RegularSections));
}

bool DoesSectionAllowLinesWithoutEquals(const wchar_t *section)
{
	return SectionInList(section, AllowLinesWithoutEquals, std::size(AllowLinesWithoutEquals))
		|| IsCommandListSection(section);
}

// Names that 3DMigoto used, mostly for 3D Vision, and this DLL does not.
// Old d3dx.ini and mod files still have them, so they are ignored without a warning.
// docs/scripting/ini/deprecated.md lists the same names.
struct DeprecatedNames {
	Section section; // A null name stands for every command list section
	const wchar_t *keys[13]; // NULL-terminated, empty if the whole section is deprecated
};

static const DeprecatedNames deprecated_names_table[] = {
	{ { L"Stereo", false }, { nullptr } },
	{ { L"Profile", false }, { nullptr } },
	{ { L"ConvergenceMap", false }, { nullptr } },
	{ { L"Logging", false }, { L"input", L"dump_all_profiles", nullptr } },
	{ { L"System", false }, { L"proxy_d3d11", L"load_library_redirect", L"hook", L"allow_check_interface",
		L"allow_create_device", L"allow_platform_update", nullptr } },
	{ { L"Device", false }, { L"allow_windowcommands", L"filter_refresh_rate", L"force_stereo",
		L"upscaling", L"upscale_mode", L"cursor_upscaling_bypass", nullptr } },
	{ { L"Rendering", false }, { L"stereo_params", L"storage_directory", L"fix_sv_position", L"fix_InvTransform",
		L"fix_ObjectPosition1", L"fix_ObjectPosition1Multiplier",
		L"fix_ObjectPosition2", L"fix_ObjectPosition2Multiplier",
		L"fix_MatrixOperand1", L"fix_MatrixOperand1Multiplier", nullptr } },
	{ { L"Hunting", false }, { L"mark_snapshot", L"take_screenshot", L"tune_enable", L"tune_step",
		L"tune1_up", L"tune1_down", L"tune2_up", L"tune2_down",
		L"tune3_up", L"tune3_down", L"tune4_up", L"tune4_down", nullptr } },
	{ { L"Key", true }, { L"separation", L"convergence", nullptr } },
	{ { L"Preset", true }, { L"separation", L"convergence", nullptr } },
	{ { nullptr, false }, { L"separation", L"convergence", nullptr } },
	{ { L"TextureOverride", true }, { L"StereoMode", nullptr } },
	{ { L"Resource", true }, { L"mode", nullptr } },
};

static bool IsDeprecatedIn(const DeprecatedNames &names, const wchar_t *section)
{
	if (!names.section.section)
		return IsCommandListSection(section);

	return SectionInList(section, &names.section, 1);
}

static const wchar_t *FindDeprecatedKey(const DeprecatedNames &names, const wchar_t *key)
{
	// Command lists allow "pre" and "post" before a command:
	key += TimingPrefixLength(key);

	for (const wchar_t *const *name = names.keys; *name; name++) {
		if (!compare_nocase(key, *name))
			return *name;
	}

	return nullptr;
}

static wstring DeprecatedNamesHeader(const DeprecatedNames &names)
{
	return names.section.section ? L"[" + wstring(names.section.section) + L"]" : L"[command list]";
}

bool get_deprecated_name(const wchar_t *section, const wchar_t *key, wstring *ret)
{
	for (const DeprecatedNames &names : deprecated_names_table) {
		if (!IsDeprecatedIn(names, section))
			continue;

		if (!key) {
			if (names.keys[0])
				continue;

			*ret = DeprecatedNamesHeader(names);
			return true;
		}

		if (const wchar_t *name = FindDeprecatedKey(names, key)) {
			*ret = DeprecatedNamesHeader(names) + L" " + name;
			return true;
		}
	}

	return false;
}

static const wchar_t* SectionPrefixFromList(const wchar_t *section, const Section section_list[], const size_t list_size)
{
	size_t len;
	size_t i;

	for (i = 0; i < list_size; i++) {
		if (section_list[i].prefix) {
			len = wcslen(section_list[i].section);
			if (!compare_nocase(section, section_list[i].section, len))
				return section_list[i].section;
		}
	}

	return nullptr;
}

const wchar_t* SectionPrefix(const wchar_t *section)
{
	const wchar_t *ret;

	ret = SectionPrefixFromList(section, CommandListSections, std::size(CommandListSections));
	if (!ret)
		ret = SectionPrefixFromList(section, RegularSections, std::size(RegularSections));
	return ret;
}

// Returns an iterator to the first element in a set that does not begin with prefix in a case insensitive way.
// Combined with set::lower_bound,
// this can be used to iterate over all elements in the sections set that begin with a given prefix.
IniSections::iterator prefix_upper_bound(IniSections &sections, const wstring &prefix)
{
	IniSections::iterator i;

	for (i = sections.lower_bound(prefix); i != sections.end(); i++) {
		if (compare_nocase(i->first.c_str(), prefix.c_str(), prefix.length()) > 0)
			return i;
	}

	return sections.end();
}

bool get_namespaced_section_name(const wstring *section, const wstring *ini_namespace, wstring *ret)
{
	const wchar_t *section_prefix = SectionPrefix(section->c_str());
	if (!section_prefix)
		return false;

	*ret = xxmi::NamespacedSectionName(section_prefix, *ini_namespace, *section);
	return true;
}

bool get_namespaced_section_name_lower(const wstring *section, const wstring *ini_namespace, wstring *ret)
{
	const wchar_t *section_prefix = SectionPrefix(section->c_str());
	if (!section_prefix)
		return false;

	*ret = xxmi::NamespacedSectionNameLower(section_prefix, *ini_namespace, *section);
	return true;
}

static bool get_section_path(const IniSections *custom_ini_sections, const wchar_t *section, wstring *ret)
{
	const IniSection *entry;

	try {
		entry = &custom_ini_sections->at(wstring(section));
	} catch (const std::out_of_range &) {
		return false;
	}

	if (entry->ini_path.empty())
		*ret = entry->ini_namespace;
	else
		*ret = entry->ini_path;

	return (!ret->empty());
}

size_t get_section_namespace_endpos(const IniSections &sections, const wchar_t *section)
{
	const wchar_t *section_prefix;

	section_prefix = SectionPrefix(section);
	if (!section_prefix)
		return 0;

	const auto it = sections.find(section);
	if (it == sections.end() || it->second.ini_namespace.empty())
		return wcslen(section_prefix);

	return wcslen(section_prefix) + it->second.ini_namespace.length() + 2;
}

bool get_namespaced_section_path(const IniSections *custom_ini_sections, const wchar_t *section, wstring *ret)
{
	wstring::size_type pos;

	if (!get_section_path(custom_ini_sections, section, ret))
		return false;

	// Strip the ini name from the end of the namespace leaving the relative path:
	pos = ret->rfind(L"\\");
	if (pos != ret->npos)
		ret->resize(pos + 1);
	else
		*ret = L"";
	return true;
}

bool ParseIniPreamble(wstring *wline, wstring *ini_namespace,
		bool (*check_condition)(wstring *, const wstring *),
		void (*log_info)(const wstring &), void (*warn)(const wstring &))
{
	size_t first, last, delim;
	wstring key, val;

	log_info(L"      " + *wline + L"\n");

	// Key / Val pair
	delim = wline->find(L"=");
	if (delim != wline->npos) {
		// Strip whitespace around delimiter:
		last = wline->find_last_not_of(L" \t", delim - 1);
		key = wline->substr(0, last + 1);
		first = wline->find_first_not_of(L" \t", delim + 1);
		if (first != wline->npos)
			val = wline->substr(first);

		if (!compare_nocase(key.c_str(), L"condition")) {
			return check_condition(&val, ini_namespace);
		}

		if (!compare_nocase(key.c_str(), L"namespace")) {
			log_info(L"        Renaming namespace \"" + *ini_namespace + L"\" -> \"" + val + L"\"\n");
			*ini_namespace = val;
			return true;
		}
	}

	warn(L"Entry outside of section: " + *wline + L"\n - [" + *ini_namespace + L"]\n");
	return true;
}


}

namespace xxmi {

std::wstring NamespacedSectionName(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section)
{
	return std::wstring(prefix) + L"\\" + ini_namespace + L"\\" + section.substr(std::wcslen(prefix));
}

std::wstring NamespacedSectionNameLower(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section)
{
	std::wstring name = NamespacedSectionName(prefix, ini_namespace, section);

	std::transform(name.begin(), name.end(), name.begin(), ::towlower);

	return name;
}

}
