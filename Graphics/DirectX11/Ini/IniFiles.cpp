#include "../IniHandler.h"
#include "../../../Script/Ini/IniParser.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniIncludes.h"
#include "../../../Script/Ini/IncludeGlob.h"
#include "../../../Script/Ini/Utf8Bom.h"
#include "../../../Platform/Windows/Os/TextFile.h"
#include "../../../Platform/Windows/Os/DirectoryEntries.h"
#include "../../../Platform/Windows/Os/TextEncoding.h"

#include <string>
#include <sstream>
#include <pcre2.h>

#include "Core/Logging/log.h"
#include "../globals.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"

#include <vector>

#include "IniShared.h"
#include "IniFiles.h"

// Parse the ini file into data structures.
// We used to use the GetPrivateProfile family of Windows API calls to parse the ini file,
// but they have the disadvantage that they open and parse the whole ini file every time they are called,
// which can lead to lengthy ini files taking a long time to parse
// (e.g. Dreamfall Chapters takes around 1 minute 45).
// By reading the ini file once we can drastically reduce that time.
//
// I considered using a third party library to provide this,
// but eventually decided against it - ini files are relatively simple and easy to parse ourselves,
// and we don't strictly adhere to the ini spec since we allow for repeated keys and lines without equals signs,
// and the order of lines is important in some sections.
// We could rely on the Windows APIs to provide these guarantees because Microsoft is highly unlikely to change their behaviour,
// but the same cannot be said of a third party library. Therefore,
// let's just do it ourselves to be sure it meets our requirements.
//
// NOTE: If adding any debugging / logging into this routine and expect to see
// it, make sure you delay calling it until after the log file has been opened!
static void ParseNamespacedIniFile(const wchar_t *ini, const wstring *ini_namespace)
{
	string bytes;
	if (!ReadIniFileBytes(ini, &bytes)) {
		LogOverlay(LOG_WARNING, "  Error opening %S\n", ini);
		return;
	}

	const char *start = bytes.data() + xxmi::Utf8BomLength(bytes);
	std::wistringstream stream(utf8_to_wstring(start, bytes.data() + bytes.size()));
	xxmi::ParseIniStream(ini_sections, stream, ini_namespace, ini_parse_policy);
}

void ParseIniFile(const wchar_t *ini)
{
	// Every load and reload parses through here, before any settings getter runs.
	RegisterIniHostPolicy();

	ini_sections.clear();

	return ParseNamespacedIniFile(ini, nullptr);
}

static bool ReadIncludeDirectory(const wchar_t *migoto_path, const wstring &rel_path,
		const vector<pcre2_code*> &exclude, AccumulatedPhaseTimer &walk_timer, xxmi::IniDirectoryEntries &entries)
{
	const wstring search_path = wstring(migoto_path) + rel_path + L"\\*";
	LogInfo("    Searching \"%S\"\n", search_path.c_str());

	AccumulatedPhaseTimer::Slice walk_slice(walk_timer);
	xxmi::ExcludeMatchData match_data(exclude);

	const bool found = EnumerateDirectoryEntries(search_path, reload_sub_timers.include_find_calls,
		[&](const wchar_t *filename, bool directory) {
			bool excluded;
			{
				AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_exclude_match);
				excluded = match_data.Matches(to_utf8(filename), exclude);
			}
			if (excluded) {
				LogInfo("    Excluding \"%S\"\n", filename);
				return;
			}

			if (!entries.AddEntry(filename, directory))
				LogDebug("    Not a directory or ini file: \"%S\"\n", filename);
		});
	if (!found)
		LogInfo("    Recursive include path \"%S\" not found\n", search_path.c_str());

	return found;
}

static void ParseIniFilesRecursive(wchar_t *migoto_path, const wstring &rel_path, vector<pcre2_code*> &exclude,
		AccumulatedPhaseTimer &walk_timer)
{
	xxmi::WalkIncludedIniFiles(rel_path,
		[&](const wstring &path, xxmi::IniDirectoryEntries &entries) {
			return ReadIncludeDirectory(migoto_path, path, exclude, walk_timer, entries);
		},
		[&](const wstring &ini_namespace) {
			const wstring ini_path = wstring(migoto_path) + ini_namespace;
			LogInfo("    Processing \"%S\"\n", ini_path.c_str());
			ParseNamespacedIniFile(ini_path.c_str(), &ini_namespace);
		});
}

static void GetUserConfigPath(const wchar_t *migoto_path)
{
	std::string tmp;
	wstring rel_path;

	GetIniString(L"Include", L"user_config", L"d3dx_user.ini", &tmp);
	rel_path = wstring(tmp.begin(), tmp.end()); // TODO: Sort out wide character mess
	if (tmp[1] != ':' && tmp[0] != '\\')
		G->config.user_config = wstring(migoto_path) + rel_path;
	else
		G->config.user_config = rel_path;
}

void ParseIncludedIniFiles()
{
	wchar_t migoto_path[MAX_PATH];
	vector<pcre2_code*> exclude;
	AccumulatedPhaseTimer walk_timer("directory walk", "directories");

	recursive_includes.clear();

	GetModuleFileName(migoto_handle, migoto_path, MAX_PATH);
	wcsrchr(migoto_path, L'\\')[1] = 0;

	// Grab the user_config path before the below code removes it from the ini_sections data structure:
	GetUserConfigPath(migoto_path);

	// Do this before removing [Include] from ini_sections. TODO:
	// Allow recursively included files to modify the exclude mid-recursion:
	exclude = xxmi::globbing_vector_to_regex(GetIniStringMultipleKeys(L"Include", L"exclude_recursive"),
		[](const wstring &message) { LogInfo("%S", message.c_str()); });

	xxmi::ParseIncludedIniFiles(ini_sections,
		[&](const wstring &rel_path) {
			const wstring ini_path = wstring(migoto_path) + rel_path;
			ParseNamespacedIniFile(ini_path.c_str(), &rel_path);
		},
		[&](const wstring &rel_path) {
			ParseIniFilesRecursive(migoto_path, rel_path, exclude, walk_timer);
		},
		[](const wstring &message) { LogInfo("%S", message.c_str()); }, WarnIniParser);

	xxmi::free_globbing_vector(exclude);
	walk_timer.Log();
}

void ParsePersistentSettings()
{
	const DWORD attrib = GetFileAttributes(G->config.user_config.c_str());
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;
	ParseNamespacedIniFile(G->config.user_config.c_str(), &G->config.user_config);
}
