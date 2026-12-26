#pragma once

#include <string_view>
#include "Core/Text.h"
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <iosfwd>

namespace xxmi {

inline std::size_t Utf8BomLength(const std::string_view bytes)
{
	if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF)
		return 3;
	return 0;
}

}

namespace xxmi {

// Length of a leading "post " or "pre " command list keyword, or 0 if there is none.
// Sets `post` when it is given and a keyword was found.
inline size_t TimingPrefixLength(const std::wstring_view key, bool *post = nullptr)
{
	constexpr std::wstring_view post_prefix = L"post ";
	constexpr std::wstring_view pre_prefix = L"pre ";

	if (StartsWithNoCase(key, post_prefix)) {
		if (post)
			*post = true;
		return post_prefix.size();
	}

	if (StartsWithNoCase(key, pre_prefix)) {
		if (post)
			*post = false;
		return pre_prefix.size();
	}

	return 0;
}

}

namespace xxmi {

struct IniLine {
	// Same syntax as std::pair, whitespace stripped around each:
	std::wstring first;
	std::wstring second;

	// For when we don't want whitespace around the equals sign stripped,
	// or when there is no equals sign (whitespace at the start and end of the whole line is still stripped):
	std::wstring raw_line;

	// Namespaced sections can determine the namespace from the section as a whole,
	// but global sections like [Present] can have lines from many different namespaces,
	// so each line stores the namespace it came from to resolve references within the namespace:
	std::wstring ini_namespace;

	IniLine(std::wstring key, std::wstring val, std::wstring line, std::wstring ini_namespace) :
		first(std::move(key)),
		second(std::move(val)),
		raw_line(std::move(line)),
		ini_namespace(std::move(ini_namespace))
	{}
};

// Whereas settings within a section are in the same order they were in the ini file.
// This will become more important as shader overrides gains more functionality and dependencies between different features form:
typedef std::vector<IniLine> IniSectionVector;

// Transparent functors:
// the transparent member typedef plus wstring_view parameters let IniSections/IniSectionMap/IniSectionSet do heterogeneous lookups
// (C++20) without constructing a temporary std::wstring key.
// Only the view form is declared:
// a parallel std::wstring overload would be ambiguous for lookups made with a bare string literal
// (const wchar_t *),
// where converting to either parameter type is an equally good match.
struct WStringInsensitiveLess {
	using is_transparent = void;

	bool operator()(std::wstring_view x, std::wstring_view y) const;
};

struct WStringInsensitiveHash {
	using is_transparent = void;

	std::size_t operator()(std::wstring_view s) const;
};

struct WStringInsensitiveEquality {
	using is_transparent = void;

	bool operator()(std::wstring_view x, std::wstring_view y) const;
};

// Unsorted maps for fast case insensitive key lookups by name
typedef std::unordered_map<std::wstring, std::wstring, WStringInsensitiveHash, WStringInsensitiveEquality> IniSectionMap;
typedef std::unordered_set<std::wstring, WStringInsensitiveHash, WStringInsensitiveEquality> IniSectionSet;

struct IniSection {
	IniSectionMap kv_map;
	IniSectionVector kv_vec;

	// Stores the ini namespace/path that this section came from.
	// ini_path is only set if a shader overrides it's namespace,
	// so we can still find shaders & resources loaded from disk next to the ini.
	// Note that there is also an ini_namespace in the IniLine structure for global sections,
	// where the namespacing can be per-line:
	std::wstring ini_namespace;
	std::wstring ini_path;
};

// std::map is used so this is sorted for iterating over a prefix:
typedef std::map<std::wstring, IniSection, WStringInsensitiveLess> IniSections;

}

namespace xxmi {

// The host supplies section conventions and diagnostics for the INI dialect.
struct IniParsePolicy {
	bool (*namespace_section)(const std::wstring *, const std::wstring *, std::wstring *);
	bool (*is_command_list_section)(const wchar_t *);
	bool (*is_regular_section)(const wchar_t *);
	bool (*allow_lines_without_equals)(const wchar_t *);
	bool (*allow_duplicate_key)(const wchar_t *, const wchar_t *);
	// Asks about the whole section when the key is null:
	bool (*get_deprecated_name)(const wchar_t *section, const wchar_t *key, std::wstring *name);
	bool (*parse_preamble)(std::wstring *, std::wstring *);
	void (*log_info)(const std::wstring &);
	void (*warn)(const std::wstring &);
};

void ParseIniStream(IniSections &sections, std::wistream &stream, const std::wstring *source_namespace,
		const IniParsePolicy &policy);

}

namespace xxmi {

bool IsCommandListSection(const wchar_t *section);
bool IsRegularSection(const wchar_t *section);
bool DoesSectionAllowLinesWithoutEquals(const wchar_t *section);
bool whitelisted_duplicate_key(const wchar_t *section, const wchar_t *key);
const wchar_t *SectionPrefix(const wchar_t *section);

// Whether the section, or the key in it when one is given, is accepted only so that old files load without a warning.
// Sets ret to its name for the log.
bool get_deprecated_name(const wchar_t *section, const wchar_t *key, std::wstring *ret);

IniSections::iterator prefix_upper_bound(IniSections &sections, const std::wstring &prefix);
bool get_namespaced_section_name(const std::wstring *section, const std::wstring *ini_namespace, std::wstring *ret);
bool get_namespaced_section_name_lower(const std::wstring *section, const std::wstring *ini_namespace, std::wstring *ret);
bool get_namespaced_section_path(const IniSections *sections, const wchar_t *section, std::wstring *ret);
size_t get_section_namespace_endpos(const IniSections &sections, const wchar_t *section);

bool ParseIniPreamble(std::wstring *line, std::wstring *ini_namespace,
		bool (*check_condition)(std::wstring *, const std::wstring *),
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));

}

namespace xxmi {

// "<prefix>\<namespace>\<name>": how a section is spelled inside an ini namespace.
// The prefix ("resource", "shaderoverride", ...) is the section kind the backend recognised on the name.
std::wstring NamespacedSectionName(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section);

std::wstring NamespacedSectionNameLower(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section);

}
