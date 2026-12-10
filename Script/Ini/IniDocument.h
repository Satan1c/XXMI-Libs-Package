#pragma once

#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace xxmi {

struct IniLine {
	// Same syntax as std::pair, whitespace stripped around each:
	std::wstring first;
	std::wstring second;

	// For when we don't want whitespace around the equals sign stripped,
	// or when there is no equals sign (whitespace at the start and end of
	// the whole line is still stripped):
	std::wstring raw_line;

	// Namespaced sections can determine the namespace from the section as
	// a whole, but global sections like [Present] can have lines from many
	// different namespaces, so each line stores the namespace it came from
	// to resolve references within the namespace:
	std::wstring ini_namespace;

	IniLine(std::wstring &key, std::wstring &val, std::wstring &line, const std::wstring &ini_namespace) :
		first(key),
		second(val),
		raw_line(line),
		ini_namespace(ini_namespace)
	{}
};

// Whereas settings within a section are in the same order they were in the ini
// file. This will become more important as shader overrides gains more
// functionality and dependencies between different features form:
typedef std::vector<IniLine> IniSectionVector;

struct WStringInsensitiveLess {
	bool operator()(const std::wstring &x, const std::wstring &y) const;
};

struct WStringInsensitiveHash {
	std::size_t operator()(const std::wstring &value) const;
};

struct WStringInsensitiveEquality {
	bool operator()(const std::wstring &x, const std::wstring &y) const;
};

// Unsorted maps for fast case insensitive key lookups by name
typedef std::unordered_map<std::wstring, std::wstring, WStringInsensitiveHash, WStringInsensitiveEquality> IniSectionMap;
typedef std::unordered_set<std::wstring, WStringInsensitiveHash, WStringInsensitiveEquality> IniSectionSet;

struct IniSection {
	IniSectionMap kv_map;
	IniSectionVector kv_vec;

	// Stores the ini namespace/path that this section came from. ini_path
	// is only set if a shader overrides it's namespace so we can still
	// find shaders & resources loaded from disk next to the ini. Note that
	// there is also an ini_namespace in the IniLine structure for global
	// sections where the namespacing can be per-line:
	std::wstring ini_namespace;
	std::wstring ini_path;
};

// std::map is used so this is sorted for iterating over a prefix:
typedef std::map<std::wstring, IniSection, WStringInsensitiveLess> IniSections;

}
