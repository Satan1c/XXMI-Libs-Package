#include "Script/Ini/IniIncludes.h"
#include <algorithm>
#include <cwctype>
#include <iterator>
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Ini/IniDocument.h"
#include <unordered_set>

namespace xxmi {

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
			if (key.starts_with(L"post ")) {
				command_key += 5;
				destination = post;
				explicit_destination = post;
			} else if (key.starts_with(L"pre ")) {
				command_key += 4;
				explicit_destination = &pre;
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

void ParseIncludedIniFiles(IniSections &sections,
		const std::function<void(const wstring &)> &include_file,
		const std::function<void(const wstring &)> &include_recursive,
		void (*log_info)(const wstring &), void (*warn)(const wstring &))
{
	IniSections include_sections;
	IniSections::iterator lower, upper, i;
	const wstring *section_id;
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	wstring *key, *val;
	std::unordered_set<wstring> seen;
	wstring namespace_path, rel_path;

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
			section_id = &i->first;
			log_info(L"[" + *section_id + L"]\n");

			xxmi::get_namespaced_section_path(&include_sections, section_id->c_str(), &namespace_path);

			section = &i->second.kv_vec;

			for (entry = section->begin(); entry < section->end(); entry++) {
				key = &entry->first;
				val = &entry->second;

				log_info(L"  " + *key + L"=" + *val + L"\n");

				rel_path = namespace_path + *val;

				// This is not a strong protection against including the same file multiple times,
				// but it is intended to ensure that this do while loop will eventually terminate.
				if (seen.count(rel_path)) {
					warn(L"File included multiple times: " + rel_path + L"\n - [" + *section_id + L"]\n");
					continue;
				}

				seen.insert(rel_path);

				switch (key->size())
				{
				case 7: // include
					if (!wcscmp(key->c_str(), L"include")) {
						include_file(rel_path);
						continue;
					}
					break;

				case 11: // user_config
					if (!wcscmp(key->c_str(), L"user_config")) {
						// Read by the caller before consuming the Include sections.
						continue;
					}
					break;

				case 17: // include_recursive / exclude_recursive
					if (key->c_str()[0] == L'i') {
						if (!wcscmp(key->c_str(), L"include_recursive")) {
							include_recursive(rel_path);
							continue;
						}
					}
					else if (key->c_str()[0] == L'e') {
						if (!wcscmp(key->c_str(), L"exclude_recursive")) {
							// Compiled by the caller before consuming the Include sections.
							continue;
						}
					}
					break;
				}

				warn(L"Unrecognised entry: " + *key + L"=" + *val + L"\n - [" + *section_id + L"] @ [" + namespace_path + L"]\n");
			}
		}
	} while (!include_sections.empty());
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
