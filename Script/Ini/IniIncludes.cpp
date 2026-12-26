#include "Script/Ini/IniIncludes.h"
#include <algorithm>
#include <cwctype>
#include <iterator>
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/Text.h"
#include "Script/Ini/IniDocument.h"

namespace xxmi {

// The commands that take no value, so they are complete without an equals sign.
static bool IsBareCommand(const std::wstring_view line)
{
	return line.substr(TimingPrefixLength(line)) == L"drawauto";
}

void CompileIniProgram(const wchar_t *section, IniSectionVector &lines, ScriptProgram &pre,
		ScriptProgram *post, const wchar_t *const *whitelist, const std::wstring_view user_namespace,
		const IniProgramParser &parse, const IniProgramWarning warn)
{
	IniSectionSet whitelisted_keys;
	VariableScope scope;
	scope.emplace_front();

	pre.ini_section = section;
	pre.post = false;
	pre.scope = &scope;
	if (post) {
		post->ini_section = section;
		post->post = true;
		post->scope = &scope;
	}

	for (auto &entry : lines) {
		auto &key = entry.first;
		auto &value = entry.second;
		auto &raw = entry.raw_line;
		// The ordered command lines are normalized independently of the key-value map.
		std::ranges::transform(key, key.begin(), towlower);
		std::ranges::transform(value, value.begin(), towlower);
		std::ranges::transform(raw, raw.begin(), towlower);

		if (key.empty() && IsBareCommand(raw))
			key = raw;

		if (whitelist) {
			auto setting = whitelist;
			for (; *setting && key != *setting; ++setting) {}
			if (*setting) {
				if (!whitelisted_keys.insert(key).second)
					warn(L"Duplicate non-command list key found: " + key + L"\n - [" + section + L"]\n");
				continue;
			}
		}

		auto *destination = &pre;
		ScriptProgram *explicit_destination = nullptr;
		const wchar_t *command_key = key.c_str();
		if (post) {
			bool is_post;
			if (const size_t prefix = TimingPrefixLength(key, &is_post)) {
				command_key += prefix;
				explicit_destination = is_post ? post : &pre;
				if (is_post)
					destination = post;
			}
		}

		if (parse({.section = section, .key = command_key, .value = &value, .raw = &raw, .destination = destination, .explicit_destination = explicit_destination,
				.pre = &pre, .post = post, .name_space = &entry.ini_namespace}))
			continue;

		// Unknown persistent entries are reported separately by the host.
		if (!user_namespace.empty() && entry.ini_namespace == user_namespace)
			continue;

		warn(L"Unrecognised entry: " + raw + L"\n - [" + section + L"] @ [" + entry.ini_namespace + L"]\n");
	}

	if (std::distance(scope.begin(), scope.end()) != 1)
		warn(std::wstring(L"Scope unbalanced\n - [") + section + L"]\n");

	pre.scope = nullptr;
	if (post)
		post->scope = nullptr;
}

}

namespace xxmi {

using std::wstring;

using IncludeCallback = std::function<void(const wstring &)>;

// The same file can be written with either slash, or with "." and ".." parts.
static wstring normalize_include_path(const std::wstring_view path)
{
	std::vector<std::wstring_view> parts;

	for (size_t start = 0; start < path.size();) {
		const size_t end = std::min(path.find_first_of(L"\\/", start), path.size());
		const std::wstring_view part = path.substr(start, end - start);
		start = end + 1;

		if (part.empty() || part == L".")
			continue;

		if (part == L".." && !parts.empty() && parts.back() != L"..")
			parts.pop_back();
		else
			parts.push_back(part);
	}

	wstring normalized;
	for (const std::wstring_view part : parts)
		normalized.append(L"\\").append(part);

	return normalized;
}

bool IsIniInFolder(const std::wstring_view ini_path, const std::wstring_view folder)
{
	// The separator keeps "ModsOld" out of "Mods", and the empty path of d3dx.ini out of every folder:
	return StartsWithNoCase(normalize_include_path(ini_path), normalize_include_path(folder) + L"\\");
}

// Read by the caller, from the main [Include] section only, before the Include sections are consumed.
static bool is_main_include_key(const wstring &key)
{
	constexpr WStringInsensitiveEquality same_key;

	return same_key(key, L"user_config") || same_key(key, L"exclude_recursive");
}

// Returns false for a key that is not an include key.
static bool run_include_key(const wstring &key, const wstring &rel_path,
		const IncludeCallback &include_file, const IncludeCallback &include_recursive)
{
	constexpr WStringInsensitiveEquality same_key;

	if (same_key(key, L"include")) {
		include_file(rel_path);
		return true;
	}

	if (same_key(key, L"include_recursive")) {
		include_recursive(rel_path);
		return true;
	}

	return false;
}

static void parse_include_section(const wstring &section_id, const wstring &namespace_path, const IniSectionVector &section,
		IniSectionSet &seen, const IncludeCallback &include_file, const IncludeCallback &include_recursive,
		void (*log_info)(const wstring &), void (*warn)(const wstring &))
{
	for (const IniLine &entry : section) {
		const wstring &key = entry.first;
		const wstring &val = entry.second;

		log_info(L"  " + key + L"=" + val + L"\n");

		if (is_main_include_key(key)) {
			if (!WStringInsensitiveEquality{}(section_id, L"Include"))
				warn(L"Ignored outside of the [Include] section in d3dx.ini: " + key + L"=" + val + L"\n - [" + section_id + L"]\n");
			continue;
		}

		const wstring rel_path = namespace_path + val;

		// This is not a strong protection against including the same file multiple times,
		// but it is intended to ensure that this do while loop will eventually terminate.
		if (!seen.insert(normalize_include_path(rel_path)).second) {
			warn(L"File included multiple times: " + rel_path + L"\n - [" + section_id + L"]\n");
			continue;
		}

		if (run_include_key(key, rel_path, include_file, include_recursive))
			continue;

		warn(L"Unrecognised entry: " + key + L"=" + val + L"\n - [" + section_id + L"] @ [" + namespace_path + L"]\n");
	}
}

void ParseIncludedIniFiles(IniSections &sections,
		const std::function<void(const wstring &)> &include_file,
		const std::function<void(const wstring &, const IncludeCallback &)> &include_recursive,
		void (*log_info)(const wstring &), void (*warn)(const wstring &))
{
	IniSections include_sections;
	IniSections::iterator lower, upper, i;
	IniSectionSet seen, loaded;
	wstring namespace_path;

	const IncludeCallback load_file = [&](const wstring &rel_path) {
		if (loaded.insert(normalize_include_path(rel_path)).second)
			include_file(rel_path);
		else
			log_info(L"    Already loaded \"" + rel_path + L"\"\n");
	};
	const IncludeCallback load_directory = [&](const wstring &rel_path) { include_recursive(rel_path, load_file); };

	do {
		// To safely allow included files to include more files,
		// we transfer the includes we currently know about into a separate data structure and remove them from the global sections data structure.
		// Then, after parsing more included files anything new in the sections data will be included from one of the newly parsed files.
		// We repeat this process until no more include files appear.
		lower = sections.lower_bound(wstring(L"Include"));
		upper = prefix_upper_bound(sections, wstring(L"Include"));
		include_sections.clear();
		include_sections.insert(lower, upper);
		sections.erase(lower, upper);

		for (i = include_sections.begin(); i != include_sections.end(); i++) {
			const wstring *section_id = &i->first;
			log_info(L"[" + *section_id + L"]\n");

			xxmi::get_namespaced_section_path(&include_sections, section_id->c_str(), &namespace_path);

			parse_include_section(*section_id, namespace_path, i->second.kv_vec, seen, load_file, load_directory, log_info, warn);
		}
	} while (!include_sections.empty());
}

void WarnOfIncludedKeys(const IniSections &sections, const std::wstring_view section,
		const std::vector<std::wstring_view> &keys, void (*warn)(const wstring &))
{
	const auto it = sections.find(section);
	if (it == sections.end())
		return;

	for (const IniLine &entry : it->second.kv_vec) {
		if (entry.ini_namespace.empty())
			continue;

		const auto same_key = [&](const std::wstring_view key) { return WStringInsensitiveEquality{}(key, entry.first); };
		if (std::ranges::any_of(keys, same_key))
			warn(L"Ignored in an included file, it only works in d3dx.ini: " + entry.raw_line
					+ L"\n - [" + it->first + L"] @ [" + entry.ini_namespace + L"]\n");
	}
}

bool IniDirectoryEntries::AddEntry(const wstring &name, const bool directory)
{
	if (directory) {
		if (name != L"." && name != L"..")
			directories.insert(name);
		return true;
	}

	if (!name.ends_with(L".ini"))
		return false;

	ini_files.insert(name);
	return true;
}

void WalkIncludedIniFiles(const wstring &rel_path,
		const std::function<bool(const wstring &, IniDirectoryEntries &)> &read_directory,
		const std::function<void(const wstring &)> &parse_file)
{
	IniDirectoryEntries entries;
	if (!read_directory(rel_path, entries))
		return;

	for (const wstring &name : entries.ini_files)
		parse_file(rel_path + L"\\" + name);

	for (const wstring &name : entries.directories)
		WalkIncludedIniFiles(rel_path + L"\\" + name, read_directory, parse_file);
}

}
