#include "IniHandler.h"
#include "../../Script/Ini/IniParser.h"
#include "../../Script/Ini/IniProgram.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "../../Script/Expressions/IndexedIniParamText.h"
#include "../../Script/Commands/CommandRegistry.h"
#include "../../Script/Host/IniHost.h"
#include "../../Core/BindHazardBarrier.h"
#include "../../Core/CacheReadTypes.h"
#include "../../Core/Sound/SoundValues.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <strsafe.h>
#include <share.h>
#include <cerrno>
#include <fstream>
#include <sstream>
#include <system_error>
#include <memory>
#include <optional>
#include <pcre2.h>

#include "../Common/log.h"
#include "globals.h"
#include "Commands/Override.h"
#include "Commands/CommandList.h"
#include "Commands/BindHazards.h"
#include "Commands/PartitionedListGates.h"
#include "D3D11DispatchDevice.h"
#include "Diagnostics/Hunting.h"
#include "Sound/SoundEngine.h"
#include "Shaders/ShaderRegex.h"
#include "Shaders/ShaderFixesIndex.h"
#include "Shaders/ShaderBytecodeRecord.h"
#include "Shaders/BlobStore.h"
#include "Diagnostics/ScopedPhaseTimer.h"
#include "../../Platform/Windows/Os/cursor.h"
#include <chrono>

#include "vector"
#include <locale>
#include <cmath>
#include <limits>
#include <cwctype>
#include <cassert>

#define INI_FILENAME L"d3dx.ini"

// List all the section prefixes which may contain a command list here and
// whether they are a prefix or an exact match. Listing a section here will not
// automatically treat it as a command list (call ParseCommandList on it to do
// that), but will mean that it will not be checked for duplicate keys (since
// it is legal for a command list to contain duplicate keys).
//
// Keys within these sections that are not part of the command list must be
// explicitly whitelisted, and these keys will be checked for duplicates by
// ParseCommandList.
//
// ParseCommandList will terminate the program if it is called on a section not
// listed here to make sure we never forget to update this.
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

// List all remaining sections so we can verify that every section listed in
// the d3dx.ini is valid and warn about any typos. As above, the boolean value
// indicates that this is a prefix, false if it is an exact match. No need to
// list a section in both lists - put it above if it is a command list section,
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
	{L"Profile", false},
	{L"Stereo", false},
	{L"ConvergenceMap", false},
};

// List of sections that will not trigger a warning if they contain a line
// without an equals sign. All command lists are also permitted this privilege
// to allow for cleaner flow control syntax (if/else/endif)
static const Section AllowLinesWithoutEquals[] = {
	{L"ShaderRegex", true},
	{L"Profile", false},
};

// Sections whose duplicate keys are allowed. A prefix entry matches any
// section whose name starts with the prefix (the original if-chain matched
// any section starting with "key", which also covered namespaced forms);
// an exact entry matches the whole section name. Keys are compared
// case-insensitively; a NULL key list allows any duplicate key.
struct DuplicateKeyWhitelist {
	const wchar_t *section;
	bool exact;
	const wchar_t *keys[4]; // NULL-terminated
};

static const DuplicateKeyWhitelist duplicate_key_whitelist[] = {
	{ L"key", false, { L"key", L"back", nullptr } },
	{ L"include", true, { nullptr } },
};

static bool whitelisted_duplicate_key(const wchar_t *section, const wchar_t *key)
{
	for (const auto &entry : duplicate_key_whitelist) {
		const bool section_matches = entry.exact
			? !_wcsicmp(section, entry.section)
			: !_wcsnicmp(section, entry.section, wcslen(entry.section));
		if (!section_matches)
			continue;

		if (!entry.keys[0])
			return true;
		for (int i = 0; entry.keys[i]; i++) {
			if (!_wcsicmp(key, entry.keys[i]))
				return true;
		}
	}

	return false;
}

static bool SectionInList(const wchar_t *section, const Section section_list[], int list_size)
{
	size_t len;
	int i;

	for (i = 0; i < list_size; i++) {
		if (section_list[i].prefix) {
			len = wcslen(section_list[i].section);
			if (!_wcsnicmp(section, section_list[i].section, len))
				return true;
		} else {
			if (!_wcsicmp(section, section_list[i].section))
				return true;
		}
	}

	return false;
}

static bool IsCommandListSection(const wchar_t *section)
{
	return SectionInList(section, CommandListSections, ARRAYSIZE(CommandListSections));
}

static bool IsRegularSection(const wchar_t *section)
{
	return SectionInList(section, RegularSections, ARRAYSIZE(RegularSections));
}

static bool DoesSectionAllowLinesWithoutEquals(const wchar_t *section)
{
	return SectionInList(section, AllowLinesWithoutEquals, ARRAYSIZE(AllowLinesWithoutEquals))
		|| IsCommandListSection(section);
}

static const wchar_t* SectionPrefixFromList(const wchar_t *section, const Section section_list[], int list_size)
{
	size_t len;
	int i;

	for (i = 0; i < list_size; i++) {
		if (section_list[i].prefix) {
			len = wcslen(section_list[i].section);
			if (!_wcsnicmp(section, section_list[i].section, len))
				return section_list[i].section;
		}
	}

	return nullptr;
}

static const wchar_t* SectionPrefix(const wchar_t *section)
{
	const wchar_t *ret;

	ret = SectionPrefixFromList(section, CommandListSections, ARRAYSIZE(CommandListSections));
	if (!ret)
		ret = SectionPrefixFromList(section, RegularSections, ARRAYSIZE(RegularSections));
	return ret;
}

using xxmi::WStringInsensitiveLess;
using xxmi::IniLine;
using xxmi::IniSection;
using xxmi::IniSections;
using xxmi::IniSectionSet;
using xxmi::IniSectionMap;

IniSections ini_sections;
std::unordered_set<wstring> recursive_includes;

// Returns an iterator to the first element in a set that does not begin with
// prefix in a case insensitive way. Combined with set::lower_bound, this can
// be used to iterate over all elements in the sections set that begin with a
// given prefix.
static IniSections::iterator prefix_upper_bound(IniSections &sections, const wstring &prefix)
{
	IniSections::iterator i;

	for (i = sections.lower_bound(prefix); i != sections.end(); i++) {
		if (_wcsnicmp(i->first.c_str(), prefix.c_str(), prefix.length()) > 0)
			return i;
	}

	return sections.end();
}

// We now emit a single warning tone after the config file is [re]loaded to get
// the shaderhackers attention if something needs to be addressed, since their
// eyes may be focussed elsewhere and may miss the notification message[s].
static bool ini_warned = false;
#define IniWarning(fmt, ...) do { \
	ini_warned = true; \
	LogOverlay(LOG_WARNING, fmt, __VA_ARGS__); \
} while (0)
#define IniWarningW(fmt, ...) do { \
	ini_warned = true; \
	LogOverlayW(LOG_WARNING, fmt, __VA_ARGS__); \
} while (0)
#define IniWarningBeep() do { \
	ini_warned = true; \
} while (0)

static void emit_ini_warning_tone()
{
	if (!ini_warned)
		return;
	ini_warned = false;
	if (G->config.gShowWarnings)
		BeepFailure();
}

static bool get_namespaced_section_name(const wstring *section, const wstring *ini_namespace, wstring *ret)
{
	const wchar_t *section_prefix = SectionPrefix(section->c_str());
	if (!section_prefix)
		return false;

	*ret = wstring(section_prefix) + wstring(L"\\") + *ini_namespace +
		wstring(L"\\") + section->substr(wcslen(section_prefix));
	return true;
}

bool get_namespaced_section_name_lower(const wstring *section, const wstring *ini_namespace, wstring *ret)
{
	bool rc;

	rc = get_namespaced_section_name(section, ini_namespace, ret);
	if (rc)
		std::transform(ret->begin(), ret->end(), ret->begin(), ::towlower);
	return rc;
}

static bool _get_section_namespace(IniSections *custom_ini_sections, const wchar_t *section, wstring *ret)
{
	try {
		*ret = custom_ini_sections->at(wstring(section)).ini_namespace;
	} catch (std::out_of_range) {
		return false;
	}
	return (!ret->empty());
}

bool get_section_namespace(const wchar_t *section, wstring *ret)
{
	return _get_section_namespace(&ini_sections, section, ret);
}

static bool _get_section_path(IniSections *custom_ini_sections, const wchar_t *section, wstring *ret)
{
	IniSection *entry;

	try {
		entry = &custom_ini_sections->at(wstring(section));
	} catch (std::out_of_range) {
		return false;
	}

	if (entry->ini_path.empty())
		*ret = entry->ini_namespace;
	else
		*ret = entry->ini_path;

	return (!ret->empty());
}

static size_t get_section_namespace_endpos(const wchar_t *section)
{
	const wchar_t *section_prefix;
	wstring ini_namespace;

	section_prefix = SectionPrefix(section);
	if (!section_prefix)
		return 0;

	if (!get_section_namespace(section, &ini_namespace))
		return wcslen(section_prefix);

	return wcslen(section_prefix) + ini_namespace.length() + 2;
}

static bool _get_namespaced_section_path(IniSections *custom_ini_sections, const wchar_t *section, wstring *ret)
{
	wstring::size_type pos;

	if (!_get_section_path(custom_ini_sections, section, ret))
		return false;

	// Strip the ini name from the end of the namespace leaving the relative path:
	pos = ret->rfind(L"\\");
	if (pos != ret->npos)
		ret->resize(pos + 1);
	else
		*ret = L"";
	return true;
}

static bool get_namespaced_section_path(const wchar_t *section, wstring *ret)
{
	return _get_namespaced_section_path(&ini_sections, section, ret);
}

bool check_include_condition(wstring *val, const wstring *ini_namespace)
{
	CommandListExpression condition;
	wstring sbuf(*val);
	float ret;

	// Expressions are case insensitive:
	std::transform(sbuf.begin(), sbuf.end(), sbuf.begin(), ::towlower);

	if (!condition.parse(&sbuf, ini_namespace, nullptr)) {
		IniWarningW(L"Unable to parse include condition: %ls\n - [%ls]\n", val->c_str(), ini_namespace->c_str());
		return false;
	}

	if (!condition.static_evaluate(&ret, nullptr)) {
		IniWarningW(L"Include condition could not be statically evaluated: %ls\n - [%ls]\n", val->c_str(), ini_namespace->c_str());
		return false;
	}

	if (!ret)
		LogInfo("        condition = false, skipping \"%S\"\n", ini_namespace->c_str());

	return !!ret;
}

static bool ParseIniPreamble(wstring *wline, wstring *ini_namespace)
{
	size_t first, last, delim;
	wstring key, val;

	LogInfo("      %S\n", wline->c_str());

	// Key / Val pair
	delim = wline->find(L"=");
	if (delim != wline->npos) {
		// Strip whitespace around delimiter:
		last = wline->find_last_not_of(L" \t", delim - 1);
		key = wline->substr(0, last + 1);
		first = wline->find_first_not_of(L" \t", delim + 1);
		if (first != wline->npos)
			val = wline->substr(first);

		if (!_wcsicmp(key.c_str(), L"condition")) {
			return check_include_condition(&val, ini_namespace);
		}

		if (!_wcsicmp(key.c_str(), L"namespace")) {
			LogInfo("        Renaming namespace \"%S\" -> \"%S\"\n", ini_namespace->c_str(), val.c_str());
			*ini_namespace = val;
			return true;
		}
	}

	IniWarningW(L"Entry outside of section: %ls\n - [%ls]\n", wline->c_str(), ini_namespace->c_str());
	return true;
}

static void WarnIniParser(const std::wstring &message)
{
	IniWarningW(L"%ls", message.c_str());
}

static const xxmi::IniParsePolicy ini_parse_policy = {
	get_namespaced_section_name,
	IsCommandListSection,
	IsRegularSection,
	DoesSectionAllowLinesWithoutEquals,
	whitelisted_duplicate_key,
	ParseIniPreamble,
	WarnIniParser,
};

static void RegisterIniHostPolicy();

static void ParseIniExcerpt(const wchar_t *excerpt)
{
	RegisterIniHostPolicy();

	std::wistringstream stream(excerpt);

	xxmi::ParseIniStream(ini_sections, stream, nullptr, ini_parse_policy);
}

static bool ReadIniFileBytes(const wchar_t *ini, string *bytes)
{
	// Text mode so CRLF line endings are translated as before.
	FILE *f = _wfsopen(ini, L"rt", _SH_DENYNO);
	if (!f)
		return false;

	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		bytes->append(buf, n);
	fclose(f);

	return true;
}

static size_t Utf8BomLength(const string &bytes)
{
	if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
		return 3;
	return 0;
}

// Parse the ini file into data structures. We used to use the
// GetPrivateProfile family of Windows API calls to parse the ini file, but
// they have the disadvantage that they open and parse the whole ini file every
// time they are called, which can lead to lengthy ini files taking a long time
// to parse (e.g. Dreamfall Chapters takes around 1 minute 45). By reading the
// ini file once we can drastically reduce that time.
//
// I considered using a third party library to provide this, but eventually
// decided against it - ini files are relatively simple and easy to parse
// ourselves, and we don't strictly adhere to the ini spec since we allow for
// repeated keys and lines without equals signs, and the order of lines is
// important in some sections. We could rely on the Windows APIs to provide
// these guarantees because Microsoft is highly unlikely to change their
// behaviour, but the same cannot be said of a third party library. Therefore,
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

	const char *start = bytes.data() + Utf8BomLength(bytes);
	std::wistringstream stream(utf8_to_wstring(start, bytes.data() + bytes.size()));
	xxmi::ParseIniStream(ini_sections, stream, ini_namespace, ini_parse_policy);
}

static void ParseIniFile(const wchar_t *ini)
{
	// Every load and reload parses through here, before any settings getter runs.
	RegisterIniHostPolicy();

	ini_sections.clear();

	return ParseNamespacedIniFile(ini, nullptr);
}

static void InsertBuiltInIniSections()
{
	static const wchar_t text[] =
		L"[BuiltInCustomShaderDisableScissorClipping]\n"
		L"scissor_enable = false\n"
		L"rasterizer_state_merge = true\n"
		L"draw = from_caller\n"
		L"handling = skip\n"

		L"[BuiltInCustomShaderEnableScissorClipping]\n"
		L"scissor_enable = true\n"
		L"rasterizer_state_merge = true\n"
		L"draw = from_caller\n"
		L"handling = skip\n"

		L"[BuiltInCommandListUnbindAllRenderTargets]\n"
		L"o0 = null\n"
		L"o1 = null\n"
		L"o2 = null\n"
		L"o3 = null\n"
		L"o4 = null\n"
		L"o5 = null\n"
		L"o6 = null\n"
		L"o7 = null\n"
		L"oD = null\n"
	;

	ParseIniExcerpt(text);
}

static pcre2_code* glob_to_regex(wstring &pattern)
{
	PCRE2_UCHAR *converted = nullptr;
	PCRE2_SIZE blength = 0;
	pcre2_code *regex = nullptr;
	string apattern(pattern.begin(), pattern.end());
	PCRE2_SIZE err_off;
	int err;

	if (pcre2_pattern_convert((PCRE2_SPTR)apattern.c_str(),
				apattern.length(), PCRE2_CONVERT_GLOB,
				&converted, &blength, nullptr)) {
		LogInfo("Bad pattern: exclude_recursive=%S\n", pattern.c_str());
		return nullptr;
	}

	regex = pcre2_compile(converted, blength, PCRE2_CASELESS, &err, &err_off, nullptr);
	if (!regex)
		LogInfo("WARNING: exclude_recursive PCRE2 regex compilation failed");

	pcre2_converted_pattern_free(converted);
	return regex;
}

static vector<pcre2_code*> globbing_vector_to_regex(const vector<wstring> &globbing_patterns)
{
	vector<pcre2_code*> ret;
	pcre2_code *regex;

	for (wstring pattern : globbing_patterns) {
		regex = glob_to_regex(pattern);
		if (regex)
			ret.push_back(regex);
	}

	return ret;
}

static void free_globbing_vector(vector<pcre2_code*> &patterns) {
	for (pcre2_code *regex : patterns)
		pcre2_code_free(regex);
}

static string to_utf8(const wstring& wstr) {
	if (wstr.empty())
		return string();
	const int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
	if (len == 0)
		return string();
	string utf8_str(len, 0);
	WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &utf8_str[0], len, nullptr, nullptr);
	return utf8_str;
}

// Reset when a config load starts and logged when it ends,
// so each reload reports its own sub-phases.
struct ReloadSubPhaseTimers {
	AccumulatedPhaseTimer include_find_calls{"include find calls", "calls"};
	AccumulatedPhaseTimer include_exclude_match{"include exclude matching", "entries"};
	AccumulatedPhaseTimer resource_file_lookup{"Resource file lookup", "files"};
	AccumulatedPhaseTimer resource_parse{"Resource parse excluding file lookup", "sections"};
	AccumulatedPhaseTimer texture_override_hash{"TextureOverride hash and fuzzy key check", "calls"};
	AccumulatedPhaseTimer texture_override_getters{"TextureOverride common getters", "calls"};
	AccumulatedPhaseTimer texture_override_command_list{"TextureOverride command list", "calls"};
	AccumulatedPhaseTimer texture_override_register{"TextureOverride registration", "calls"};
	AccumulatedPhaseTimer texture_override_finish{"TextureOverride sort and register lists", "calls"};
	AccumulatedPhaseTimer command_list_parse{"command list parse", "lists"};
	AccumulatedPhaseTimer command_list_compile{"command list parser chain", "lists"};

	void Log()
	{
		resource_parse.Exclude(resource_file_lookup);

		include_find_calls.Log();
		include_exclude_match.Log();
		resource_file_lookup.Log();
		resource_parse.Log();
		texture_override_hash.Log();
		texture_override_getters.Log();
		texture_override_command_list.Log();
		texture_override_register.Log();
		texture_override_finish.Log();
		command_list_parse.Log();
		command_list_compile.Log();
	}
};

static ReloadSubPhaseTimers reload_sub_timers;

// One match data per pattern, made once per directory rather than per entry.
class ExcludeMatchData {
public:
	explicit ExcludeMatchData(const vector<pcre2_code*> &patterns)
	{
		for (pcre2_code *regex : patterns)
			data.push_back(pcre2_match_data_create_from_pattern(regex, nullptr));
	}

	~ExcludeMatchData()
	{
		for (pcre2_match_data *md : data)
			pcre2_match_data_free(md);
	}

	ExcludeMatchData(const ExcludeMatchData &) = delete;
	ExcludeMatchData &operator=(const ExcludeMatchData &) = delete;

	vector<pcre2_match_data*> data;
};

static bool matches_globbing_vector(wchar_t *filename, vector<pcre2_code*> &patterns, ExcludeMatchData &match_data) {
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_exclude_match);
	string afilename;
	int rc;

	// In a lot of cases we just use fake conversion to/from wstring,
	// because we assume the d3dx.ini is ASCII (at some point we should
	// eliminate all unecessary uses of wchar_t/wstring). Since this is a
	// filename, it can contain legitimate unicode characters, so we should
	// convert it properly to UTF8:
	afilename = to_utf8(filename); // Replaced deprecated wstring_convert with custom optimized function

	for (size_t i = 0; i < patterns.size(); i++) {
		rc = pcre2_match(patterns[i], (PCRE2_SPTR)afilename.c_str(), PCRE2_ZERO_TERMINATED, 0, 0, match_data.data[i], nullptr);
		if (rc > 0)
			return true;
	}

	return false;
}

static HANDLE timed_find_first_file(const wstring &search_path, WIN32_FIND_DATA *find_data)
{
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_find_calls);

	return FindFirstFile(search_path.c_str(), find_data);
}

static BOOL timed_find_next_file(HANDLE hFind, WIN32_FIND_DATA *find_data)
{
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_find_calls);

	return FindNextFile(hFind, find_data);
}

static void ParseIniFilesRecursive(wchar_t *migoto_path, const wstring &rel_path, vector<pcre2_code*> &exclude,
	AccumulatedPhaseTimer &walk_timer)
{
	std::set<wstring, WStringInsensitiveLess> ini_files, directories;
	WIN32_FIND_DATA find_data;
	HANDLE hFind;
	wstring search_path, ini_path, ini_namespace;

	search_path = wstring(migoto_path) + rel_path + L"\\*";
	LogInfo("    Searching \"%S\"\n", search_path.c_str());

	std::optional<AccumulatedPhaseTimer::Slice> walk_slice;
	walk_slice.emplace(walk_timer);

	// We want to make sure the order will be consistent in case of any
	// interactions between mods, so we read the entire directory, sort it
	// in a case insensitive manner, then process the matching files &
	// directories in the same order every time

	ExcludeMatchData match_data(exclude);

	hFind = timed_find_first_file(search_path, &find_data);
	if (hFind == INVALID_HANDLE_VALUE) {
		LogInfo("    Recursive include path \"%S\" not found\n", search_path.c_str());
		return;
	}

	do {
		if (matches_globbing_vector(find_data.cFileName, exclude, match_data)) {
			LogInfo("    Excluding \"%S\"\n", find_data.cFileName);
			continue;
		}

		if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (wcscmp(find_data.cFileName, L".") && wcscmp(find_data.cFileName, L".."))
				directories.insert(wstring(find_data.cFileName));
		} else if (!wcscmp(find_data.cFileName + wcslen(find_data.cFileName) - 4, L".ini")) {
			ini_files.insert(wstring(find_data.cFileName));
		} else {
			LogDebug("    Not a directory or ini file: \"%S\"\n", find_data.cFileName);
		}
	} while (timed_find_next_file(hFind, &find_data));

	FindClose(hFind);
	walk_slice.reset();

	for (wstring i: ini_files) {
		ini_namespace = rel_path + wstring(L"\\") + i;
		ini_path = wstring(migoto_path) + ini_namespace;
		LogInfo("    Processing \"%S\"\n", ini_path.c_str());
		ParseNamespacedIniFile(ini_path.c_str(), &ini_namespace);
	}

	for (wstring i: directories) {
		ini_namespace = rel_path + wstring(L"\\") + i;
		ParseIniFilesRecursive(migoto_path, ini_namespace, exclude, walk_timer);
	}
}

static bool IniHasKey(const wchar_t *section, const wchar_t *key)
{
	try {
		return !!ini_sections.at(section).kv_map.count(key);
	} catch (std::out_of_range) {
		return false;
	}
}

static void _GetIniSection(IniSections *custom_ini_sections, IniSectionVector **key_vals, std::wstring_view section)
{
	static IniSectionVector empty_section_vector;

	try {
		// std::map::at() has no heterogeneous overload; only find() is view-transparent.
		*key_vals = &custom_ini_sections->at(std::wstring(section)).kv_vec;
	} catch (std::out_of_range) {
		LogDebug("WARNING: GetIniSection() called on a section not in the ini_sections map: %.*S\n", (int)section.size(), section.data());
		*key_vals = &empty_section_vector;
	}
}

void GetIniSection(IniSectionVector **key_vals, std::wstring_view section)
{
	xxmi::host::GetIniSection(ini_sections, key_vals, section);
}

const std::wstring& GetIniSectionNamespace(const wchar_t* section)
{
	auto it = ini_sections.find(section);

	if (it != ini_sections.end() && !it->second.ini_namespace.empty())
		return it->second.ini_namespace;

	return G->config.gDefaultNamespace;
}

const std::wstring& GetIniNamespace(const wchar_t* section, const wstring* override)
{
	return override ? *override : GetIniSectionNamespace(section);
}

// This emulates the behaviour of the old GetPrivateProfileString API to
// facilitate switching to our own ini parser. Later we might consider changing
// the return values (e.g. return found/not found instead of string length),
// but we need to check that we don't depend on the existing behaviour first.
// Note that it is the only GetIni...() function that does not perform any
// automatic logging of present values
int GetIniString(std::wstring_view section, std::wstring_view key, const wchar_t *def,
	wchar_t *ret, unsigned size)
{
	int rc;
	bool found = false;

	auto ini_section = ini_sections.find(section);

	// Switch from try-catch to more explicit and efficient checks
	if (ini_section != ini_sections.end()) {
		auto& kv_map = ini_section->second.kv_map;
		auto kv_pair = kv_map.find(key);
		if (kv_pair != kv_map.end()) {
			const std::wstring& val = kv_pair->second;
			// Note that we now use wcsncpy_s here with _TRUNCATE rather
			// than wcscpy_s, because it turns out the later may just kill
			// us immediately on overflow depending on the invalid
			// parameter handler (refer to issue #84), and this way we more
			// closely match the behaviour of GetPrivateProfileString.
			if (wcsncpy_s(ret, size, val.c_str(), _TRUNCATE)) {
				// Funky return code of GetPrivateProfileString Not
				// sure if we depend on this - if we don't I'd like a
				// nicer return code or to raise an exception.
				IniWarningW(L"\"%.*ls=%ls\" too long\n - [%.*ls]\n", (int)key.size(), key.data(), val.c_str(), (int)section.size(), section.data());
				rc = size - 1;
			} else {
				// I'd also rather not have to calculate the string
				// length if we don't use it
				rc = (int)wcslen(ret);
			}
			found = true;
		}
	}
	if (!found) {
		if (def) {
			if (wcscpy_s(ret, size, def)) {
				// If someone passed in a default value that is
				// too long, treat it as a programming error
				// and terminate:
				DoubleBeepExit();
			} else
				rc = (int)wcslen(ret);
		} else {
			// Return an empty string
			ret[0] = L'\0';
			rc = 0;
		}
	}

	return rc;
}

// Variant of the above that fills out a std::string, and doesn't bother about
// all that size nonsense. There is no std::wstring variant of this because I
// want to refactor out all our uses of wide characters that came from the ini
// file courtesy of the old ini parsing API, and adding a new function that
// returns wide characters would be counter-productive to that goal.
bool GetIniString(std::wstring_view section, std::wstring_view key, const wchar_t *def, std::string *ret)
{
	std::wstring wret;
	bool found = false;

	if (!ret) {
		LogInfo("BUG: Misuse of GetIniString()\n");
		DoubleBeepExit();
	}

	// Switch from try-catch to more explicit and efficient checks
	auto ini_section = ini_sections.find(section);
	if (ini_section != ini_sections.end()) {
		auto& kv_map = ini_section->second.kv_map;
		auto kv_pair = kv_map.find(key);
		if (kv_pair != kv_map.end()) {
			wret = kv_pair->second;
			found = true;
		}
	}
	if (!found) {
		if (def)
			wret = def;
		else
			wret = L"";
	}

	// TODO: Get rid of all the wide character strings that the old ini
	// parsing API forced on us so we don't need this re-conversion:
	*ret = std::string(wret.begin(), wret.end());
	return found;
}

// For sections that allow the same key to be used multiple times with
// different values, fills out a vector with all values of the key
static std::vector<std::wstring> GetIniStringMultipleKeys(const wchar_t *section, const wchar_t *key)
{
	std::vector<std::wstring> ret;
	IniSectionVector *sv = nullptr;
	IniSectionVector::iterator entry;

	GetIniSection(&sv, section);
	for (entry = sv->begin(); entry < sv->end(); entry++) {
		if (!_wcsicmp(key, entry->first.c_str()))
			ret.push_back(entry->second);
	}

	return ret;
}

// Helper functions to parse common types and log their values. TODO: Convert
// more of this file to use these where appropriate
int GetIniStringAndLog(std::wstring_view section, std::wstring_view key,
		const wchar_t *def, wchar_t *ret, unsigned size)
{
	int rc = GetIniString(section, key, def, ret, size);

	if (rc)
		LogInfo("  %.*S=%S\n", (int)key.size(), key.data(), ret);

	return rc;
}

static bool GetIniStringAndLog(std::wstring_view section, std::wstring_view key,
		const wchar_t *def, std::string *ret)
{
	bool rc = GetIniString(section, key, def, ret);

	if (rc)
		LogInfo("  %.*S=%s\n", (int)key.size(), key.data(), ret->c_str());

	return rc;
}

inline std::wstring NormalizeString(const std::wstring& value)
{
	std::wstring normalized = value;
	std::transform(normalized.begin(), normalized.end(), normalized.begin(), towlower);
	return normalized;
}

template<typename T, typename Converter>
bool ParseIniExpression(
	const wstring* ini_namespace_override,
	const wchar_t* section,
	const wchar_t* key,
	const wstring& value,
	T& out,
	bool warn,
	Converter&& convert,
	bool normalize = true)
{
	const wstring& ini_namespace = GetIniNamespace(section, ini_namespace_override);

	// Expression parsing is case-insensitive.
	const wstring& expression_text = normalize ? NormalizeString(value) : value;

	CommandListExpression expression;

	if (!expression.parse(&expression_text, &ini_namespace, nullptr))
	{
		if (warn)
		{
			IniWarningW(
				L"Unable to parse %ls expression for \"%ls\": \"%ls\"\n"
				L" - [%ls] @ [%ls]\n",
				IniValueTypeName<T>::value, key, value.c_str(),
				section, ini_namespace.c_str());
		}
		return false;
	}

	float expression_value;

	if (!expression.static_evaluate(&expression_value, nullptr, true))
	{
		if (warn)
		{
			IniWarningW(
				L"%ls expression for \"%ls\" cannot be statically evaluated: \"%ls\"\n"
				L" - [%ls] @ [%ls]\n",
				IniValueTypeName<T>::value, key, value.c_str(),
				section, ini_namespace.c_str());
		}
		return false;
	}

	if (!convert(expression_value, out))
	{
		if (warn)
		{
			IniWarningW(
				L"Expression result \"%f\" for \"%ls\" %ls conversion is invalid: \"%ls\"\n"
				L" - [%ls] @ [%ls]\n",
				expression_value, key, IniValueTypeName<T>::value, value.c_str(),
				section, ini_namespace.c_str());
		}
		return false;
	}

	return true;
}

inline bool ConvertExpressionToFloat(float expr, float& out) noexcept
{
	// Preserve the evaluated IEEE-754 value, including NaN and ±infinity.
	out = expr;
	return true;
}

bool ParseFloatValue(const wchar_t* section, const wchar_t* key, const wstring& val, float& out, bool warn = true, const wstring* ini_namespace_override = nullptr)
{
	if (xxmi::TryParseFloatLiteral(val, out))
		return true;

	return ParseIniExpression(ini_namespace_override, section, key, val, out, warn, ConvertExpressionToFloat);
}

inline void LogIniFloat(const wchar_t* key, float value)
{
	LogInfoW(L"  %ls=%f\n", key, value);
}

inline void LogIniInt(const wchar_t* key, int value)
{
	LogInfoW(L"  %ls=%d\n", key, value);
}

inline void LogIniBool(const wchar_t* key, bool value)
{
	LogInfoW(L"  %ls=%d\n", key, value ? 1 : 0);
}

static void WarnIniHost(const std::wstring& message)
{
	IniWarningW(L"%ls", message.c_str());
}

static const std::wstring* IniHostSectionNamespace(const wchar_t* section)
{
	return &GetIniSectionNamespace(section);
}

// The host's expression evaluator: literal parsing already succeeded on the
// portable side, so this runs the DX11 CommandListExpression machinery.
// `value` is the text to parse (lower-cased for bool), `raw` the text the
// legacy diagnostics quoted. Failures are reported here with the legacy
// wording when `warn` is on; `warned` tells the host to stay silent. The
// host applies the per-type conversion (saturating int, NaN-as-false bool,
// IEEE-preserving float) from the raw evaluated value returned here.
static bool EvaluateIniHostExpression(const wchar_t* section, const wchar_t* key,
		const std::wstring& value, const std::wstring& raw,
		const wchar_t* type_name, bool warn,
		bool& warned, bool& parsed, float& out)
{
	const wstring& ini_namespace = GetIniNamespace(section, nullptr);

	CommandListExpression expression;
	if (!expression.parse(&value, &ini_namespace, nullptr)) {
		warned = warn;
		if (warn) {
			IniWarningW(
				L"Unable to parse %ls expression for \"%ls\": \"%ls\"\n"
				L" - [%ls] @ [%ls]\n",
				type_name, key, raw.c_str(),
				section, ini_namespace.c_str());
		}
		parsed = false;
		return false;
	}

	float expression_value;
	if (!expression.static_evaluate(&expression_value, nullptr, true)) {
		warned = warn;
		if (warn) {
			IniWarningW(
				L"%ls expression for \"%ls\" cannot be statically evaluated: \"%ls\"\n"
				L" - [%ls] @ [%ls]\n",
				type_name, key, raw.c_str(),
				section, ini_namespace.c_str());
		}
		parsed = false;
		return false;
	}

	parsed = true;
	out = expression_value;
	return true;
}

static void DebugIniHost(const std::wstring& message)
{
	LogDebugW(L"%ls", message.c_str());
}

static const xxmi::host::IniHostPolicy ini_host_policy = {
	EvaluateIniHostExpression,
	WarnIniHost,
	DebugIniHost,
	LogIniInt,
	LogIniBool,
	LogIniFloat,
	IniHostSectionNamespace,
};

static bool ini_host_policy_registered = false;

static void RegisterIniHostPolicy()
{
	xxmi::host::SetIniHostPolicy(ini_host_policy);
	ini_host_policy_registered = true;
}

// Without the policy the portable getters silently stay literal-only,
// so a missing registration must be loud instead.
static void RequireIniHostPolicy(const char *func)
{
	if (ini_host_policy_registered)
		return;

	LogOverlay(LOG_DIRE, "ERROR: %s: INI host policy not registered before reading settings\n", func);
	assert(ini_host_policy_registered);
}

float GetIniFloat(std::wstring_view section, std::wstring_view key, float def, bool* found)
{
	RequireIniHostPolicy(__func__);

	return xxmi::host::GetIniFloat(ini_sections, section, key, def, found);
}

int GetIniInt(std::wstring_view section, std::wstring_view key, int def, bool* found, bool warn)
{
	RequireIniHostPolicy(__func__);

	return xxmi::host::GetIniInt(ini_sections, section, key, def, found, warn);
}

bool GetIniBool(std::wstring_view section, std::wstring_view key, bool def, bool* found, bool warn)
{
	RequireIniHostPolicy(__func__);

	return xxmi::host::GetIniBool(ini_sections, section, key, def, found, warn);
}

static UINT64 GetIniHash(const wchar_t *section, const wchar_t *key, UINT64 def, bool *found)
{
	std::string val;
	UINT64 ret = def;
	int len;

	if (found)
		*found = false;

	if (GetIniString(section, key, nullptr, &val)) {
		if (sscanf_s(val.c_str(), "%16llx%n", &ret, &len) != 1 || len != val.length()) {
			const wstring ini_namespace = ini_sections[section].ini_namespace;
			IniWarningW(L"Hash parse error: %ls=%S\n - [%ls] @ [%ls]\n", key, val.c_str(), section, ini_namespace.c_str());
			ret = def;
		} else {
			if (found)
				*found = true;
			LogInfo("  %S=%016llx\n", key, ret);
		}
	}

	return ret;
}

static int GetIniHexString(const wchar_t *section, const wchar_t *key, int def, bool *found)
{
	std::string val;
	int ret = def;
	int len;

	if (found)
		*found = false;

	if (GetIniString(section, key, nullptr, &val)) {
		if (sscanf_s(val.c_str(), "%x%n", &ret, &len) != 1 || len != val.length()) {
			const wstring ini_namespace = ini_sections[section].ini_namespace;
			IniWarningW(L"Hex string parse error: %ls=%S\n - [%ls] @ [%ls]\n", key, val.c_str(), section, ini_namespace.c_str());
			ret = def;
		} else {
			if (found)
				*found = true;
			LogInfo("  %S=%x\n", key, ret);
		}
	}

	return ret;
}

// VS2013 BUG WORKAROUND: Make sure this class has a unique type name!
class EnumParseError: public exception {} enumParseError;

static int ParseEnum(const wchar_t *str, const wchar_t *prefix, const wchar_t *names[], int names_len, int first)
{
	size_t prefix_len;
	const wchar_t *ptr = str;
	int i;

	if (prefix) {
		prefix_len = wcslen(prefix);
		if (!_wcsnicmp(ptr, prefix, prefix_len))
			ptr += prefix_len;
	}

	for (i = first; i < names_len; i++) {
		if (!_wcsicmp(ptr, names[i]))
			return i;
	}

	throw enumParseError;
}

static int GetIniEnum(const wchar_t *section, const wchar_t *key, int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], int names_len, int first)
{
	wchar_t val[MAX_PATH];
	int ret = def;

	if (found)
		*found = false;

	if (GetIniString(section, key, 0, val, MAX_PATH)) {
		try {
			ret = ParseEnum(val, prefix, names, names_len, first);
			if (found)
				*found = true;
			LogInfo("  %S=%S\n", key, val);
		} catch (EnumParseError) {
			IniWarningW(L"Unrecognised Enum: %ls=%ls\n - [%ls]\n", key, val, section);
		}
	}

	return ret;
}

// wchar_t* specialisation. Has character limit
// Want to remove this eventually, though since MarkingMode uses it and
// the DirectXTK API uses wide characters we might keep it around.
template <class T1, class T>
T GetIniEnumClass(std::wstring_view section, std::wstring_view key, T def, bool *found,
		EnumName_t<const wchar_t *, T> const *enum_names)
{
	wchar_t val[MAX_PATH];
	T ret = def;
	bool tmp_found;

	if (found)
		*found = false;

	if (GetIniString(section, key, 0, val, MAX_PATH)) {
		ret = lookup_enum_val<const wchar_t *, T>(enum_names, val, def, &tmp_found);
		if (tmp_found) {
			if (found)
				*found = tmp_found;
			LogInfo("  %.*S=%S\n", (int)key.size(), key.data(), val);
		} else {
			IniWarningW(L"Unknown Enum: %.*ls=%ls\n - [%.*ls]\n", (int)key.size(), key.data(), val, (int)section.size(), section.data());
		}
	}

	return ret;
}

template <class T>
T GetIniEnumClass(std::wstring_view section, std::wstring_view key, T def, bool *found,
		EnumName_t<const wchar_t *, T> const *enum_names)
{
	return GetIniEnumClass<const wchar_t *, T>(section, key, def, found, enum_names);
}

// char* specialisation of the above. No character limit
template <class T1, class T>
T GetIniEnumClass(std::wstring_view section, std::wstring_view key, T def, bool *found,
		EnumName_t<const char *, T> const *enum_names)
{
	string val;
	T ret = def;
	bool tmp_found;

	if (found)
		*found = false;

	if (GetIniString(section, key, 0, &val)) {
		ret = lookup_enum_val<const char *, T>(enum_names, val.c_str(), def, &tmp_found);
		if (tmp_found) {
			if (found)
				*found = tmp_found;
			LogInfo("  %.*S=%s\n", (int)key.size(), key.data(), val.c_str());
		} else {
			IniWarningW(L"Unknown Enum: %.*ls=%S\n - [%.*ls]\n", (int)key.size(), key.data(), val.c_str(), (int)section.size(), section.data());
		}
	}

	return ret;
}

// Explicit template expansion is necessary to generate these functions for
// the compiler to generate them so they can be used from other source files:
template TransitionType GetIniEnumClass<const char *, TransitionType>(std::wstring_view section, std::wstring_view key, TransitionType def, bool *found,
		EnumName_t<const char *, TransitionType> const *enum_names);
template MarkingMode GetIniEnumClass<const wchar_t *, MarkingMode>(std::wstring_view section, std::wstring_view key, MarkingMode def, bool *found,
		EnumName_t<const wchar_t *, MarkingMode> const *enum_names);

// For options that used to be booleans and are now integers. Boolean values
// (0/1/true/false/yes/no/on/off) will continue retuning 0/1 for backwards
// compatibility and integers will return the integer value
static int GetIniBoolOrInt(const wchar_t *section, const wchar_t *key, int def, bool *found)
{
	int ret;
	bool tmp_found;

	ret = GetIniBool(section, key, !!def, &tmp_found, false);
	if (tmp_found) {
		if (found)
			*found = tmp_found;
		return ret;
	}

	return GetIniInt(section, key, def, found, false);
}

// For options that used to be booleans or integers and are now enums. Boolean
// values (0/1/true/false/yes/no/on/off) will continue retuning 0/1 for
// backwards compatibility, integers will return the integer value (provided it
// is within the range of the enum), otherwise the enum will be used.
static int GetIniBoolIntOrEnum(const wchar_t *section, const wchar_t *key, int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], int names_len, int first)
{
	int ret;
	bool tmp_found;

	ret = GetIniEnum(section, key, def, &tmp_found, prefix, names, names_len, first);

	if (tmp_found && ret >= 0 && ret < names_len) {
		if (found)
			*found = tmp_found;
		return ret;
	}

	return GetIniBoolOrInt(section, key, def, found);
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

static void ParseIncludedIniFiles()
{
	IniSections include_sections;
	IniSections::iterator lower, upper, i;
	const wstring *section_id;
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	wstring *key, *val;
	std::unordered_set<wstring> seen;
	wstring namespace_path, rel_path, ini_path;
	wchar_t migoto_path[MAX_PATH];
	vector<pcre2_code*> exclude;
	AccumulatedPhaseTimer walk_timer("directory walk", "directories");

	recursive_includes.clear();

	GetModuleFileName(migoto_handle, migoto_path, MAX_PATH);
	wcsrchr(migoto_path, L'\\')[1] = 0;

	// Grab the user_config path before the below code removes it from the
	// ini_sections data structure:
	GetUserConfigPath(migoto_path);

	// Do this before removing [Include] from ini_sections. TODO: Allow
	// recursively included files to modify the exclude mid-recursion:
	exclude = globbing_vector_to_regex(GetIniStringMultipleKeys(L"Include", L"exclude_recursive"));

	do {
		// To safely allow included files to include more files, we
		// transfer the includes we currently know about into a
		// separate data structure and remove them from the global
		// ini_sections data structure. Then, after parsing more
		// included files anything new in the ini_sections data
		// will be included from one of the newly parsed files. We
		// repeat this process until no more include files appear.
		lower = ini_sections.lower_bound(wstring(L"Include"));
		upper = prefix_upper_bound(ini_sections, wstring(L"Include"));
		include_sections.clear();
		include_sections.insert(lower, upper);
		ini_sections.erase(lower, upper);

		for (i = include_sections.begin(); i != include_sections.end(); i++) {
			section_id = &i->first;
			LogInfo("[%S]\n", section_id->c_str());

			_get_namespaced_section_path(&include_sections, section_id->c_str(), &namespace_path);

			_GetIniSection(&include_sections, &section, section_id->c_str());

			for (entry = section->begin(); entry < section->end(); entry++) {
				key = &entry->first;
				val = &entry->second;

				LogInfo("  %S=%S\n", key->c_str(), val->c_str());

				rel_path = namespace_path + *val;

				// This is not a strong protection against including the same file multiple times,
				// but it is intended to ensure that this do while loop will eventually terminate.
				if (seen.count(rel_path)) {
					IniWarningW(L"File included multiple times: %ls\n - [%ls]\n", rel_path.c_str(), section_id->c_str());
					continue;
				}

				seen.insert(rel_path);

				switch (key->size())
				{
				case 7: // include
					if (!wcscmp(key->c_str(), L"include")) {
						ini_path = wstring(migoto_path) + rel_path;
						ParseNamespacedIniFile(ini_path.c_str(), &rel_path);
						continue;
					}
					break;

				case 11: // user_config
					if (!wcscmp(key->c_str(), L"user_config")) {
						// Handled below
						continue;
					}
					break;

				case 17: // include_recursive / exclude_recursive
					if (key->c_str()[0] == L'i') {
						if (!wcscmp(key->c_str(), L"include_recursive")) {
							ParseIniFilesRecursive(migoto_path, rel_path, exclude, walk_timer);
							continue;
						}
					}
					else if (key->c_str()[0] == L'e') {
						if (!wcscmp(key->c_str(), L"exclude_recursive")) {
							// Handled above
							continue;
						}
					}
					break;
				}

				IniWarningW(L"Unrecognised entry: %ls=%ls\n - [%ls] @ [%ls]\n",
					key->c_str(), val->c_str(), section_id->c_str(), namespace_path.c_str());
			}
		}
	} while (!include_sections.empty());

	free_globbing_vector(exclude);
	walk_timer.Log();
}

static void ParsePersistentSettings()
{
	const DWORD attrib = GetFileAttributes(G->config.user_config.c_str());
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;
	ParseNamespacedIniFile(G->config.user_config.c_str(), &G->config.user_config);
}

bool starts_with_any(const std::wstring& str, const std::unordered_set<std::wstring>& prefixes)
{
	return std::any_of(prefixes.begin(), prefixes.end(),
		[&](const std::wstring& prefix) {
			return str.compare(0, prefix.size(), prefix) == 0;
		});
}

static void RegisterPresetKeyBindings()
{
	KeyOverrideType type;
	shared_ptr<InputListener> preset;
	int delay, release_delay;
	IniSections::iterator lower, upper, i;
	vector<wstring> keys;
	vector<wstring> back;

	lower = ini_sections.lower_bound(wstring(L"Key"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Key"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();
		shared_ptr<KeyOverrideCycle> cycle_preset;
		shared_ptr<KeyOverride> key_preset;

		LogInfo("[%S]\n", id);

		keys = GetIniStringMultipleKeys(id, L"Key");
		back = GetIniStringMultipleKeys(id, L"Back");
		if (keys.empty() && back.empty()) {
			IniWarningW(L"Missing Key=\n - [%ls]\n", id);
			continue;
		}

		type = GetIniEnumClass(id, L"type", KeyOverrideType::ACTIVATE, nullptr, KeyOverrideTypeNames);

		delay = GetIniInt(id, L"delay", 0, nullptr);
		release_delay = GetIniInt(id, L"release_delay", 0, nullptr);

		// Only keys declared by INIs from "recursive_includes" paths should be disabled by "input_disable_mode = mods".
		const bool is_mod = starts_with_any(i->second.ini_path.empty() ? i->second.ini_namespace : i->second.ini_path, recursive_includes);
		const InputDisableScope input_disable_scope = is_mod ? InputDisableScope::MODS : InputDisableScope::ALL;

		if (type == KeyOverrideType::CYCLE) {
			cycle_preset = make_shared<KeyOverrideCycle>();
			shared_ptr<KeyOverrideCycleBack> cycle_back = make_shared<KeyOverrideCycleBack>(cycle_preset);
			preset = cycle_preset;
			for (wstring key : back)
				RegisterKeyBinding(L"Back", key.c_str(), cycle_back, 0, delay, release_delay, input_disable_scope);
		} else {
			key_preset = make_shared<KeyOverride>(type);
			preset = key_preset;
		}

		if (cycle_preset)
			ParseKeyOverrideCycleSection(*cycle_preset, id);
		else
			ParseOverrideSection(*key_preset, id);

		for (wstring key : keys)
			RegisterKeyBinding(L"Key", key.c_str(), preset, 0, delay, release_delay, input_disable_scope);
	}
}

static void EnumeratePresetOverrideSections()
{
	wstring preset_id;
	IniSections::iterator lower, upper, i;

	presetOverrides.clear();

	lower = ini_sections.lower_bound(wstring(L"Preset"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Preset"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();

		// Convert to lower case
		preset_id = id;
		std::transform(preset_id.begin(), preset_id.end(), preset_id.begin(), ::towlower);

		// Construct a preset in the global list:
		presetOverrides[preset_id];
	}
}

static void ParsePresetOverrideSections()
{
	PresetOverrideMap::iterator i;
	PresetOverride *preset;

	for (i = begin(presetOverrides); i != end(presetOverrides); i++) {
		const wchar_t *id = i->first.c_str();
		preset = &i->second;

		LogInfo("[%S]\n", id);

		// Read parameters from ini
		ParseOverrideSection(*preset, id);
		preset->unique_triggers_required = GetIniInt(id, L"unique_triggers_required", 0, nullptr);
	}
}

static const char* type_to_format(float type)
{
	return "%f%n";
}

static const char* type_to_format(unsigned int type)
{
	return "%u%n";
}

static const char* type_to_format(signed int type)
{
	return "%i%n";
}

static const char* type_to_format(unsigned short type)
{
	return "%hu%n";
}

static const char* type_to_format(signed short type)
{
	return "%hi%n";
}

static const char* type_to_format(unsigned char type)
{
	return "%hhu%n";
}

static const char* type_to_format(signed char type)
{
	return "%hhi%n";
}

template <typename T>
static std::vector<T> string_to_typed_array(std::istringstream *tokens)
{
	std::string token;
	std::vector<T> list;
	T val = 0;
	int ret, len;
	unsigned uval;

	while (std::getline(*tokens, token, ' ')) {
		if (token.empty())
			continue;

		ret = sscanf_s(token.c_str(), "0x%x%n", &uval, &len);
		if (ret != 0 && ret != EOF && len == token.length()) {
			// Reinterpret the 32bit unsigned integer as whatever
			// type we are supposed to be returning.
			// Classic endian bug: This conversion only works in
			// little-endian when converting to a smaller type
			list.push_back(*(T*)&uval);
			continue;
		}

		ret = sscanf_s(token.c_str(), type_to_format(val), &val, &len);
		if (ret != 0 && ret != EOF && len == token.length()) {
			list.push_back(val);
			continue;
		}

		IniWarningW(L"String-to-typed-array parse error: %S\n", token.c_str());
	}

	return list;
}

template <typename T>
static void ConstructInitialData(CustomResource *custom_resource, std::istringstream *tokens)
{
	std::vector<T> vals;

	vals = string_to_typed_array<T>(tokens);

	// We use malloc() here because the custom resource may realloc() the
	// buffer to the correct size when substantiating:
	custom_resource->initial_data_size = sizeof(T) * vals.size();
	custom_resource->initial_data = malloc(custom_resource->initial_data_size);
	if (!custom_resource->initial_data) {
		IniWarning("ERROR allocating initial data\n");
		return;
	}

	memcpy(custom_resource->initial_data, vals.data(), custom_resource->initial_data_size);
}


static void ConstructInitialDataNorm(CustomResource *custom_resource, std::istringstream *tokens, int bytes, bool snorm)
{
	std::vector<float> vals;
	union {
		void *union_buf;
		unsigned short *unorm16_buf;
		signed short *snorm16_buf;
		unsigned char *unorm8_buf;
		signed char *snorm8_buf;
	};
	unsigned i;
	float val;

	vals = string_to_typed_array<float>(tokens);

	// We use malloc() here because the custom resource may realloc() the
	// buffer to the correct size when substantiating:
	custom_resource->initial_data_size = bytes * vals.size();
	custom_resource->initial_data = malloc(custom_resource->initial_data_size);
	if (!custom_resource->initial_data) {
		IniWarning("ERROR allocating initial data\n");
		return;
	}

	union_buf = custom_resource->initial_data;

	for (i = 0; i < vals.size(); i++) {
		val = vals[i];

		if (isnan(val)) {
			IniWarning("Special value unsupported as normalized integer: %f\n", val);
			val = 0;
		} else if (snorm) {
			if (val < -1.0 || val > 1.0)
				IniWarning("Value out of [-1, +1] range: %f\n", val);
			val = std::max(std::min(val, 1.0f), -1.0f);
		} else {
			if (val < 0.0 || val > 1.0)
				IniWarning("Value out of [0, +1] range: %f\n", val);
			val = std::max(std::min(val, 1.0f), 0.0f);
		}

		if (bytes == 2) {
			if (snorm)
				snorm16_buf[i] = (signed short)(val * 0x7fff);
			else
				unorm16_buf[i] = (unsigned short)(val * 0xffff);
		} else {
			if (snorm)
				snorm8_buf[i] = (signed char)(val * 0x7f);
			else
				unorm8_buf[i] = (unsigned char)(val * 0xff);
		}
	}
}

static void ConstructInitialDataString(CustomResource *custom_resource, std::string *data)
{
	// Currently this requires a byte array format, though we could
	// possibly add utf32 (... or the worst-of-all-worlds utf16) in the
	// future to support text shaders with international character support.
	// The format cannot currently be specified inline, though we will
	// allow it to be implied if not specified.
	switch(custom_resource->override_format) {
	case (DXGI_FORMAT)-1:
		custom_resource->format = DXGI_FORMAT_R8_UINT;
		// Fall through
	case DXGI_FORMAT_R8_UINT:
	case DXGI_FORMAT_R8_SINT:
		custom_resource->initial_data_size = data->length() - 2;
		custom_resource->initial_data = malloc(custom_resource->initial_data_size);
		if (!custom_resource->initial_data) {
			IniWarning("ERROR allocating initial data\n");
			return;
		}
		memcpy(custom_resource->initial_data, data->c_str() + 1, custom_resource->initial_data_size);
		return;
	default:
		IniWarning("Unsupported format for specifying initial data as text\n");
		return;
	}
}

static void ParseResourceInitialData(CustomResource *custom_resource, const wchar_t *section)
{
	std::string setting, token;
	int format_size = 0;
	int format_type = 0;
	DXGI_FORMAT format;

	if (!GetIniStringAndLog(section, L"data", nullptr, &setting))
		return;

	std::istringstream tokens(setting);

	switch (custom_resource->override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			break;
		default:
			IniWarningW(L"Initial data currently only supported on buffers\n - [%ls]\n", section);
			// TODO: Support Textures as well (remember to fill out row/depth pitch)
			return;
	}

	if (!custom_resource->filename.empty()) {
		IniWarningW(L"Initial data and filename cannot be used together\n - [%ls]\n", section);
		return;
	}

	// Check for text data:
	if (setting.length() >= 2 && setting.front() == '"' && setting.back() == '"')
		return ConstructInitialDataString(custom_resource, &setting);

	// The format can be specified inline as the first entry in the data
	// line, or separately as its own setting. Specifying it inline is
	// mostly intended for structured buffers, where the resource doesn't
	// have one format, but we might still want to specify initial data,
	// and we will need a format for that. Later we might expand this to
	// allow formats to be specified elsewhere in the data line to switch
	// parsing formats on the fly for more complex structured buffers.
	// e.g. data = R32_FLOAT 1 2 3 4
	std::getline(tokens, token, ' ');
	format = ParseFormatString(token.c_str(), false);
	if (format == (DXGI_FORMAT)-1) {
		format = custom_resource->override_format;
		tokens.seekg(0);
	}

	switch (format) {
	case DXGI_FORMAT_R32G32B32A32_FLOAT:
	case DXGI_FORMAT_R32G32B32_FLOAT:
	case DXGI_FORMAT_R32G32_FLOAT:
	case DXGI_FORMAT_D32_FLOAT:
	case DXGI_FORMAT_R32_FLOAT:
		ConstructInitialData<float>(custom_resource, &tokens);
		break;

	case DXGI_FORMAT_R32G32B32A32_UINT:
	case DXGI_FORMAT_R32G32B32_UINT:
	case DXGI_FORMAT_R32G32_UINT:
	case DXGI_FORMAT_R32_UINT:
		ConstructInitialData<unsigned int>(custom_resource, &tokens);
		break;

	case DXGI_FORMAT_R32G32B32A32_SINT:
	case DXGI_FORMAT_R32G32B32_SINT:
	case DXGI_FORMAT_R32G32_SINT:
	case DXGI_FORMAT_R32_SINT:
		ConstructInitialData<signed int>(custom_resource, &tokens);
		break;

	// TODO: 16-bit floats:
	// case DXGI_FORMAT_R16G16B16A16_FLOAT:
	// case DXGI_FORMAT_R16G16_FLOAT:
	// case DXGI_FORMAT_R16_FLOAT:
	// 	break;

	case DXGI_FORMAT_R16G16B16A16_UNORM:
	case DXGI_FORMAT_R16G16_UNORM:
	case DXGI_FORMAT_D16_UNORM:
	case DXGI_FORMAT_R16_UNORM:
		ConstructInitialDataNorm(custom_resource, &tokens, 2, false);
		break;

	case DXGI_FORMAT_R16G16B16A16_SNORM:
	case DXGI_FORMAT_R16G16_SNORM:
	case DXGI_FORMAT_R16_SNORM:
		ConstructInitialDataNorm(custom_resource, &tokens, 2, true);
		break;

	case DXGI_FORMAT_R16G16B16A16_UINT:
	case DXGI_FORMAT_R16G16_UINT:
	case DXGI_FORMAT_R16_UINT:
		ConstructInitialData<unsigned short>(custom_resource, &tokens);
		break;

	case DXGI_FORMAT_R16G16B16A16_SINT:
	case DXGI_FORMAT_R16G16_SINT:
	case DXGI_FORMAT_R16_SINT:
		ConstructInitialData<signed short>(custom_resource, &tokens);
		break;

	case DXGI_FORMAT_R8G8B8A8_UNORM:
	case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
	case DXGI_FORMAT_R8G8_UNORM:
	case DXGI_FORMAT_R8_UNORM:
	case DXGI_FORMAT_A8_UNORM:
	case DXGI_FORMAT_R8G8_B8G8_UNORM:
	case DXGI_FORMAT_G8R8_G8B8_UNORM:
	case DXGI_FORMAT_B8G8R8A8_UNORM:
	case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
	// TODO: Not positive if I want to auto-expand the unused field to 0,
	// or parse it like the A8 versions. Putting off the decision:
	//	case DXGI_FORMAT_B8G8R8X8_UNORM:
	//	case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
		ConstructInitialDataNorm(custom_resource, &tokens, 1, false);
		break;

	case DXGI_FORMAT_R8G8B8A8_SNORM:
	case DXGI_FORMAT_R8G8_SNORM:
	case DXGI_FORMAT_R8_SNORM:
		ConstructInitialDataNorm(custom_resource, &tokens, 1, true);
		break;

	case DXGI_FORMAT_R8G8B8A8_UINT:
	case DXGI_FORMAT_R8G8_UINT:
	case DXGI_FORMAT_R8_UINT:
		ConstructInitialData<unsigned char>(custom_resource, &tokens);
		break;

	case DXGI_FORMAT_R8G8B8A8_SINT:
	case DXGI_FORMAT_R8G8_SINT:
	case DXGI_FORMAT_R8_SINT:
		ConstructInitialData<signed char>(custom_resource, &tokens);
		break;

	// TODO: case DXGI_FORMAT_R1_UNORM:

	default:
		IniWarningW(L"Unsupported format %S for specifying initial data\n - [%ls]\n", token.c_str(), section);
		return;
	}
}

static void ParseUavCounterKey(const wchar_t* section_name, CustomResource* custom_resource)
{
	int value = GetIniInt(section_name, L"uav_counter", -1, nullptr);

	if (!xxmi::ParseUavCounter(value, &custom_resource->uav_counter))
		IniWarningW(L"Invalid uav_counter: %d (use 0 or more, or -1 to leave the count alone)\n - [%ls]\n", value, section_name);
}

// If this section was not in the main d3dx.ini,
// look for a file relative to the config it came from first,
// then try relative to the 3DMigoto directory:
static wstring resolve_section_filename(const wchar_t* section_name, const wchar_t* filename)
{
	wstring namespace_path;
	get_namespaced_section_path(section_name, &namespace_path);

	bool found = false;
	wchar_t path[MAX_PATH];

	if (!namespace_path.empty()) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, namespace_path.c_str());
		wcscat(path, filename);

		if (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES)
			found = true;
	}

	if (!found) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, filename);
	}

	return path;
}

static CustomResource* ParseResourceSection(const wchar_t* section_name, const wchar_t* resource_id_suffix)
{
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.resource_parse);
	wchar_t setting[MAX_PATH];

	wstring resource_id(section_name);
	if (resource_id_suffix != nullptr) {
		resource_id += L"_";
		resource_id += resource_id_suffix;
	}

	// Convert section name to lower case so our keys will be consistent in the unordered_map:
	std::transform(resource_id.begin(), resource_id.end(), resource_id.begin(), ::towlower);

	// Empty Resource sections are valid (think of them as a
	// sort of variable declaration), so explicitly construct a
	// CustomResource for each one. Use the [] operator so the
	// default constructor will be used:
	CustomResource* custom_resource = &customResources[resource_id];
	custom_resource->name = resource_id;
	custom_resource->pool_index = -2;

	custom_resource->max_copies_per_frame = GetIniInt(section_name, L"max_copies_per_frame", 0, nullptr);

	if (GetIniStringAndLog(section_name, L"filename", 0, setting, MAX_PATH)) {
		AccumulatedPhaseTimer::Slice lookup_slice(reload_sub_timers.resource_file_lookup);
		custom_resource->filename = resolve_section_filename(section_name, setting);
	}

	custom_resource->override_type = GetIniEnumClass(section_name, L"type", CustomResourceType::INVALID, nullptr, CustomResourceTypeNames);

	if (GetIniString(section_name, L"format", 0, setting, MAX_PATH)) {
		custom_resource->override_format = ParseFormatString(setting, true);
		if (custom_resource->override_format == (DXGI_FORMAT)-1) {
			IniWarningW(L"Unknown format \"%ls\"\n - [%ls]\n", setting, section_name);
		} else {
			LogInfo("  format=%s\n", TexFormatStr(custom_resource->override_format));
		}
	}

	custom_resource->override_color_space = GetIniEnumClass(section_name, L"color_space", CustomColorSpace::DEFAULT, nullptr, CustomColorSpaceNames);
	custom_resource->override_width = GetIniInt(section_name, L"width", -1, nullptr);
	custom_resource->override_height = GetIniInt(section_name, L"height", -1, nullptr);
	custom_resource->override_depth = GetIniInt(section_name, L"depth", -1, nullptr);
	custom_resource->override_mips = GetIniInt(section_name, L"mips", -1, nullptr);
	custom_resource->override_array = GetIniInt(section_name, L"array", -1, nullptr);
	custom_resource->override_msaa = GetIniInt(section_name, L"msaa", -1, nullptr);
	custom_resource->override_msaa_quality = GetIniInt(section_name, L"msaa_quality", -1, nullptr);
	custom_resource->override_byte_width = GetIniInt(section_name, L"byte_width", -1, nullptr);
	custom_resource->override_stride = GetIniInt(section_name, L"stride", -1, nullptr);
	ParseUavCounterKey(section_name, custom_resource);

	custom_resource->width_multiply = GetIniFloat(section_name, L"width_multiply", 1.0f, nullptr);
	custom_resource->height_multiply = GetIniFloat(section_name, L"height_multiply", 1.0f, nullptr);

	if (GetIniStringAndLog(section_name, L"bind_flags", 0, setting, MAX_PATH)) {
		custom_resource->override_bind_flags = parse_enum_option_string<const wchar_t*, CustomResourceBindFlags, wchar_t*>
			(CustomResourceBindFlagNames, setting, nullptr);
	}

	if (GetIniStringAndLog(section_name, L"misc_flags", 0, setting, MAX_PATH)) {
		custom_resource->override_misc_flags = parse_enum_option_string<const wchar_t*, ResourceMiscFlags, wchar_t*>
			(ResourceMiscFlagNames, setting, nullptr);
	}

	ParseResourceInitialData(custom_resource, section_name);

	return custom_resource;
}

static CustomResourcePool* ParseResourcePoolSection(const wchar_t* section_name)
{
	int pool_size = GetIniInt(section_name, L"pool_size", 1, nullptr);

	if (pool_size < 1)
		return nullptr;

	wstring pool_id = section_name;
	std::transform(pool_id.begin(), pool_id.end(), pool_id.begin(), ::towlower);

	CustomResourcePool* pool = &customResourcePools[pool_id];

	pool->name = pool_id;

	pool->index_type = GetIniEnumClass(section_name, L"pool_index_type", PoolIndexType::RING, nullptr, PoolIndexTypeNames);
	pool->lazy_initialization = GetIniBool(section_name, L"pool_lazy_initialization", true, nullptr);
	pool->element_type_switch_reset = GetIniBool(section_name, L"pool_element_type_switch_reset", true, nullptr);
	pool->allocate_slot_on_missing = GetIniBool(section_name, L"pool_allocate_slot_on_missing", false, nullptr);
	
	int expiration_timeout_frames = GetIniInt(section_name, L"pool_expiration_timeout_frames", -1, nullptr);
	if (expiration_timeout_frames >= 0)
		pool->expiration_timeout_frames = (unsigned)expiration_timeout_frames;
	pool->reset_expired_elements = GetIniBool(section_name, L"pool_expiration_reset_elements", true, nullptr);
	pool->read_refreshes_expiration = GetIniBool(section_name, L"pool_expiration_refresh_on_read", false, nullptr);
	
	int spatial_radius = GetIniInt(section_name, L"pool_spatial_radius", 1, nullptr);
	if (spatial_radius < 1) {
		IniWarningW(L"Specified spatial radius \"%d\" is below minimum \"1\".\n - [%ls]\n", spatial_radius, pool->name.c_str());
		spatial_radius = 1;
	}
	pool->spatial_radius = spatial_radius;

	pool->resource_template = ParseResourceSection(section_name, L"template");

	pool->resource_template->pool = pool;
	pool->resource_template->pool_index = -1;

	bool persist_variables = GetIniBool(section_name, L"pool_persist_variables", false, nullptr);
	if (persist_variables && pool->index_type != PoolIndexType::RING) {
		persist_variables = false;
		IniWarningW(L"Pool variables persistence is not supported for \"%ls\" index type (\"ring\" index only feature).\n - [%ls]\n",
			lookup_enum_name(PoolIndexTypeNames, pool->index_type), pool->name.c_str());
	}

	pool->variable_template = std::make_unique<CommandListVariable> (
		pool_id + L"_template",
		GetIniFloat(section_name, L"pool_variable_default_value", 0, nullptr),
		persist_variables ? VariableFlags::PERSIST : VariableFlags::NONE
	);

	pool->Initialize(pool_size);

	return pool;
}

// An ini value the audio engine would reject is clamped with a warning,
// not quietly: a sound at a speed nobody asked for is hard to explain.
static float GetClampedIniFloat(const wchar_t *section, const wchar_t *key,
		float def, float low, float high)
{
	xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(
			GetIniFloat(section, key, def, nullptr), def, low, high);

	if (result.clamp == xxmi::core::SoundClamp::NOT_A_NUMBER)
		IniWarningW(L"  %ls is not a number, using %g\n", key, def);
	else if (result.clamp == xxmi::core::SoundClamp::CLAMPED)
		IniWarningW(L"  %ls must be between %g and %g\n", key, low, high);

	return result.value;
}

// A [Sound*] section names a wav and how an ini wants it played.
// The file is resolved the same way a [Resource*] filename is:
// beside the ini that declared it first, then beside the dll.
static void ParseSoundSection(const wchar_t *section_name)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(section_name, L"filename", 0, setting, MAX_PATH)) {
		IniWarningW(L"[%ls] has no filename\n", section_name);
		return;
	}

	wstring path = resolve_section_filename(section_name, setting);

	// volume and speed are both multipliers, speed on the sound's own rate,
	// so it is a pitch shift as well;
	// overlap decides whether a play starts a voice of its own,
	// or restarts the one the section owns:
	float volume = GetClampedIniFloat(section_name, L"volume", 1.0f, 0.0f, SoundEngine::max_volume);
	float speed = GetClampedIniFloat(section_name, L"speed", 1.0f,
			SoundEngine::min_speed, SoundEngine::max_speed);
	bool loop = GetIniBool(section_name, L"loop", false, nullptr);
	bool overlap = GetIniBool(section_name, L"overlap", false, nullptr);

	SoundEngine::Declare(section_name, path, volume, speed, loop, overlap);
}

static void ParseSoundSections()
{
	SoundEngine::forget_sounds();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Sound"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Sound"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		LogInfoW(L"[%s]\n", i->first.c_str());
		ParseSoundSection(i->first.c_str());
	}
}

// A mod's buffers load as one group and its textures as another:
// the declaring ini (its namespace) plus whether the file becomes a buffer.
static wstring file_group_key(const wchar_t* section_name, const CustomResource* custom_resource)
{
	wstring ini_namespace;
	get_section_namespace(section_name, &ini_namespace);

	return ini_namespace + (custom_resource->IsBuffer() ? L"|buffer" : L"|texture");
}

static void ParseResourceSections()
{
	// Edges point at entries of the maps cleared below:
	ClearDeferredBindFlags();
	customResourcePools.clear();
	customResources.clear();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Pool"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Pool"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		ParseResourcePoolSection(section_name.c_str());
	}

	lower = ini_sections.lower_bound(wstring(L"Resource"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Resource"));

	std::map<wstring, std::vector<CustomResource*>> file_groups;

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		CustomResource *custom_resource = ParseResourceSection(section_name.c_str(), nullptr);
		if (G->resources.async_resource_load && !custom_resource->filename.empty())
			file_groups[file_group_key(section_name.c_str(), custom_resource)].push_back(custom_resource);
	}

	for (const auto &group : file_groups)
		group_custom_resource_reads(group.second);
}

static ResourceFilter* ParseFilterSection(const wchar_t* section_name)
{
	wchar_t setting[MAX_PATH];

	wstring filter_id(section_name);

	// Convert section name to lower case so our keys will be consistent in the unordered_map:
	std::transform(filter_id.begin(), filter_id.end(), filter_id.begin(), ::towlower);

	ResourceFilter* filter = &resourceFilters[filter_id];
	filter->name = filter_id;

	if (GetIniString(section_name, L"match_format", 0, setting, MAX_PATH)) {
		filter->match_format = ParseFormatString(setting, true);
		if (filter->match_format == (DXGI_FORMAT)-1) {
			IniWarningW(L"Unknown match_format \"%ls\"\n - [%ls]\n", setting, section_name);
		}
		else {
			LogInfo("  match_format=%s\n", TexFormatStr(filter->match_format));
			filter->is_empty = false;
		}
	}

	bool found = false;
	filter->match_dhash = GetIniHash(section_name, L"match_dhash", 0, &found);
	if (found)
		filter->is_empty = false;

	filter->match_confidence = GetIniFloat(section_name, L"match_confidence", 0.75f, &found);
	filter->match_confidence = std::min(std::max(0.0f, filter->match_confidence), 1.0f);
	if (found)
		filter->is_empty = false;

	return filter;
}

static void ParseFilterSections()
{
	resourceFilters.clear();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Filter"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Filter"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		ParseFilterSection(section_name.c_str());
	}
}

static bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, wstring *rhs, wstring *raw_line,
		CommandList *command_list,
		CommandList *explicit_command_list,
		CommandList *pre_command_list,
		CommandList *post_command_list,
		const wstring *ini_namespace)
{
	using xxmi::IniCommandLine;
	static constexpr xxmi::CommandParser parsers[] = {
		// An invalid compound line is already reported:
		// the plain parsers would take its key "$x +" for "$x".
		[](const IniCommandLine &line) {
			return ParseCommandListCompoundAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.post, line.name_space) != CompoundAssignmentResult::NOT_COMPOUND;
		},
		[](const IniCommandLine &line) {
			return ParseCommandListVariableAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.post, line.name_space);
		},
		[](const IniCommandLine &line) {
			return line.raw && !line.explicit_destination &&
				ParseCommandListFlowControl(line.section, line.raw, line.pre, line.post, line.name_space);
		},
		[](const IniCommandLine &line) {
			return ParseCommandListGeneralCommands(line.section, line.key, line.value,
					line.explicit_destination, line.pre, line.post, line.name_space);
		},
		[](const IniCommandLine &line) {
			return ParseCommandListIniParamOverride(line.section, line.key, line.value, line.destination, line.name_space);
		},
		// An invalid indexed key is already reported.
		[](const IniCommandLine &line) {
			return xxmi::IndexedIniParamPrefixLength(line.key) != 0;
		},
		[](const IniCommandLine &line) {
			return ParseCommandListResourceCopyTargetDirective(line.section, line.key, line.value, line.destination, line.name_space);
		},
		[](const IniCommandLine &line) {
			return ParseCommandListResourceFilterTargetDirective(line.section, line.key, line.value, line.destination, line.name_space);
		},
	};

	return xxmi::host::ParseCommandListLine({ini_section, lhs, rhs, raw_line, command_list,
			explicit_command_list, pre_command_list, post_command_list, ini_namespace}, parsers);
}

static bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, const wchar_t *rhs, wstring *raw_line,
		CommandList *command_list,
		const wstring *ini_namespace)
{
	wstring srhs = wstring(rhs);

	return ParseCommandListLine(ini_section, lhs, &srhs, raw_line, command_list, command_list, nullptr, nullptr, ini_namespace);
}

static void WarnBindConflict(BindHazardTracker &tracker, CommandList *command_list, size_t old_count,
		const wchar_t *section, const wstring &ini_namespace)
{
	if (command_list->commands.size() <= old_count)
		return;

	std::optional<BindConflict> conflict = tracker.OnCommand(*command_list->commands.back());
	if (!conflict)
		return;

	IniWarningW(L"%ls bound as input %ls and output %ls, the input bind will be dropped\n - [%ls] @ [%ls]\n",
			conflict->resource.c_str(), conflict->input_slot.c_str(), conflict->output_slot.c_str(),
			section, ini_namespace.c_str());
}

// This tries to parse each line in a section in order as part of a command
// list. A list of keys that may be parsed elsewhere can be passed in so that
// it can warn about unrecognised keys and detect duplicate keys that aren't
// part of the command list.
static void ParseCommandList(const wchar_t *id,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wchar_t *whitelist[], bool register_command_lists=true)
{
	AccumulatedPhaseTimer::Slice parse_slice(reload_sub_timers.command_list_parse);

	// Catch command-list section names missing from CommandListSections.
	if (!IsCommandListSection(id)) {
		LogInfoW(L"BUG: ParseCommandList() called on a section not in the CommandListSections list: %s\n", id);
		DoubleBeepExit();
	}

	LogDebug("Registering command list: %S\n", id);
	if (register_command_lists) {
		registered_command_lists.push_back(pre_command_list);
		if (post_command_list)
			registered_command_lists.push_back(post_command_list);
	}

	IniSectionVector *section = nullptr;
	GetIniSection(&section, id);
	BindHazardTracker pre_hazards, post_hazards;

	AccumulatedPhaseTimer::Slice compile_slice(reload_sub_timers.command_list_compile);
	xxmi::CompileIniProgram(id, *section, *pre_command_list, post_command_list, whitelist, G->config.user_config,
		[&](const xxmi::IniCommandLine &line) {
			const size_t command_count = line.destination->commands.size();
			CommandNamespaceRecorder namespaces(id, line.pre, line.post);
			if (!ParseCommandListLine(line.section, line.key, line.value, line.raw,
					line.destination, line.explicit_destination, line.pre, line.post, line.name_space))
				return false;
			namespaces.Record(*line.name_space);

			LogInfoW(L"  %ls\n", line.raw->c_str());
			if (xxmi::IsBindHazardBarrier(line.key, *line.raw)) {
				pre_hazards.Reset();
				post_hazards.Reset();
			}

			WarnBindConflict(line.destination == line.pre ? pre_hazards : post_hazards,
					line.destination, command_count, line.section, *line.name_space);
			return true;
		}, WarnIniParser);
}

CommandListVariable* RegisterGlobalVariable(wstring& name, float* fval, VariableFlags flags)
{
	std::pair<CommandListVariables::iterator, bool> inserted = command_list_globals.emplace(name, CommandListVariable{ name, *fval, flags });
	if (!inserted.second) {
		return nullptr;
	}

	if (flags & VariableFlags::PERSIST)
		persistent_variables.emplace_back(&inserted.first->second);

	if (!fval)
		LogInfo("  global %S\n", name.c_str());
	else
		LogInfo("  global %S=%f\n", name.c_str(), *fval);

	return &inserted.first->second;
}

static void ParseConstantsSection()
{
	VariableFlags flags;
	IniSectionVector* section = nullptr;
	wstring* key, * val, name;
	const wchar_t* name_pos;
	const wstring* ini_namespace;

	// The naming on this one is historical - [Constants] used to define
	// iniParams that couldn't change, then later we allowed them to be
	// changed by key inputs and this became the initial state, and now
	// this is implemented as a command list run on immediate context
	// creation & config reload, which allows it to be used for any one
	// time initialisation.
	LogInfo("[Constants]\n");

	// We pass this section in two stages - the first pass is only looking
	// for global variable declarations, and the second pass is as any
	// other command list (with one extra flag to tell it not to warn about
	// the "global" keyword). The reason for this is so that a global
	// variable defined in an included config file can be set from the
	// [Constants] section in the main d3dx.ini or potentially another
	// config file (d3dx_user.ini?). This covers cases such as setting the
	// 3dvision2sbs mode, but still ensures that setting the variable will
	// throw an error if 3dvision2sbs.ini was not included.

	command_list_globals.clear();
	persistent_variables.clear();
	GetIniSection(&section, L"Constants");

	// Process Globals while Compacting the Vector in-place.
	//
	// Previously each Global was Removed with vector::erase(), which
	// Shifted every Following IniLine and therefore repeatedly Assigned
	// it's Four WStrings. Instead, move each Non-Global Entry down once and
	// Re:Size the Vector after the Pass.
	size_t write_index = 0;

	for (size_t read_index = 0; read_index < section->size(); ++read_index)
	{
		IniLine& entry = (*section)[read_index];

		key = &entry.first;
		val = &entry.second;
		ini_namespace = &entry.ini_namespace;

		// The Variable Name will either be in the Key if this Line
		// also includes an assignment, or in raw_line if it does not:
		if (!key->empty())
			name = *key;
		else
			name = entry.raw_line;

		// Convert Variable Name to Lower Case since Ini Files are
		// supposed to be Case Insensitive:
		for (wchar_t& c : name)
			c = xxmi::ascii_tolower(c);

		// Globals do not Support Pre/Post since they are Declarations
		// with Static Initialisers where Pre/Post doesn't make sense
		// (and [Constants] doesn't Support them as yet either)

		flags = parse_enum_option_string_prefix<const wchar_t*, VariableFlags>
			(VariableFlagNames, name.c_str(), &name_pos);

		if (!(flags & VariableFlags::GLOBAL))
		{
			// Keep Non-Global Entries in their Original Order.
			// Move instead of Copy so the WStrings are Transferred
			// without Allocating/Copying their Contents.
			if (write_index != read_index)
				(*section)[write_index] = std::move(entry);

			++write_index;
			continue;
		}

		name = name_pos;

		if (!xxmi::valid_variable_name(name)) {
			IniWarningW(L"Illegal Global Variable Name: \"%ls\"\n - [Constants] @ [%ls]\n", name.c_str(), ini_namespace->c_str());
			continue;
		}

		if (!ini_namespace->empty())
			name = xxmi::get_namespaced_var_name_lower(name, ini_namespace);

		// Initialisation is Optional and Deferred until the Command List is Run.
		// If the Initialiser is Present and Simple.
		float fval = 0.0f;
		if (!val->empty())
		{
			if (!ParseFloatValue(L"Constants", key->c_str(), *val, fval, true, ini_namespace))
				continue;
		}

		if (!RegisterGlobalVariable(name, &fval, flags)) {
			IniWarningW(L"Redeclaration of %ls\n - [Constants] @ [%ls]\n", name.c_str(), ini_namespace->c_str());
			continue;
		}

		// Global Entries are Intentionally not Copied into the Compacted
		// Vector, so they will not be Processed during the Second Pass.
	}

	// Remove the Trailing Entries left behind by the Compacting Pass.
	section->erase(section->begin() + write_index, section->end());
}

static const wchar_t *true_false_overrule[] = {
	L"false", // GetIniBoolIntOrEnum will also accept 0/false/no/off
	L"true", // GetIniBoolIntOrEnum will also accept 1/true/yes/on
	L"overrule", // GetIniBoolIntOrEnum will also accept 2
};

static void check_shaderoverride_duplicates(bool duplicate, const wchar_t *id, ShaderOverride *override, UINT64 hash)
{
	int allow_duplicates;

	// Options to permit ShaderOverride sections with duplicate hashes.
	// This has to be explicitly opted in to and the section names still
	// have to be unique (or namespaced), and Note that you won't get
	// warnings of duplicate settings between the sections, but at least we
	// try not to clobber their values from earlier sections with the
	// defaults.
	allow_duplicates = GetIniBoolIntOrEnum(id, L"allow_duplicate_hash", 0, nullptr,
			nullptr, true_false_overrule, ARRAYSIZE(true_false_overrule), 0);

	if (allow_duplicates == 2 || override->allow_duplicate_hashes == 2) {
		// Overrule - one section said it doesn't care if any other
		// sections have the same hash. Mostly for use with third party
		// mods where a mod author may not be able to change another
		// mod directly, but has confirmed that the two are ok to work
		// together. Far from perfect since it might allow other actual
		// conflicts to go through unchecked, but a reasonable
		// compromise.
		allow_duplicates = 2;
	} else {
		// Cooperative - all sections sharing the same hash must opt in
		// and will warn if even one section does not. This is intended
		// that scripts will set this flag on any sections they create
		// so that if a user creates a ShaderOverride with the same
		// hash they will get a warning at first, but can choose to
		// allow it so that they can add their own commands without
		// having to merge them with the section from the script,
		// allowing all the auto generated sections to be grouped
		// together. The section names still have to be distinct, which
		// offers protection against scripts adding multiple identical
		// sections if run multiple times.
		allow_duplicates = allow_duplicates && override->allow_duplicate_hashes;
	}

	if (duplicate && !allow_duplicates) {
		IniWarningW(L"Possible Mod Conflict: Duplicate ShaderOverride hash=%16llx\n"
			   "[%ls]\n"
			   "[%ls]\n"
			   "If this is intentional, add allow_duplicate_hash=true or allow_duplicate_hash=overrule to suppress warning\n",
			   hash, override->first_ini_section.c_str(), id);
	}

	override->allow_duplicate_hashes = allow_duplicates;
}

static void warn_deprecated_shaderoverride_options(const wchar_t *id, ShaderOverride *override)
{
	if (override->depth_filter != DepthBufferFilter::NONE) {
	        LogOverlay(LOG_NOTICE, "NOTICE: [%S] used deprecated depth_filter option. Consider texture filtering for more flexibility:\n"
	                               "\n"
	                               "[%S]\n"
	                               "x = oD\n"
	                               "\n"
	                               "In the shader:\n"
	                               "if (asint(IniParams[0].x) == asint(-0.0)) {\n"
	                               "    // No depth buffer bound\n"
	                               "} else {\n"
	                               "    // Depth buffer bound\n"
	                               "}\n"
	                               "\n"
	                               "Or in assembly:\n"
	                               "dcl_resource_texture1d (float,float,float,float) t120\n"
	                               "ld_indexable(texture1d)(float,float,float,float) r0.x, l(0, 0, 0, 0), t120.xyzw\n"
	                               "ieq r0.x, r0.x, l(0x80000000)\n"
	                               "if_nz r0.x\n"
	                               "    // No depth buffer bound\n"
	                               "else\n"
	                               "    // Depth buffer bound\n"
	                               "endif\n"
	                        , id, id);
	}
}

// List of keys in [ShaderOverride] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *ShaderOverrideIniKeys[] = {
	L"hash",
	L"allow_duplicate_hash",
	L"depth_filter",
	L"model",
	L"disable_scissor",
	L"filter_index",
	nullptr
};
static void ParseShaderOverrideSections()
{
	IniSections::iterator lower, upper, i;
	wchar_t setting[MAX_PATH];
	const wchar_t *id;
	ShaderOverride *override;
	UINT64 hash;
	bool duplicate, found;
	bool disable_scissor;

	// Lock entire routine. This can be re-inited live.  These shaderoverrides
	// are unlikely to be changing much, but for consistency.
	//  We actually already lock the entire config reload, so this is redundant -DSS
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	G->shaders_d3d11.shader_override_generation++;
	G->shaders_d3d11.mShaderOverrideMap.clear();

	lower = ini_sections.lower_bound(wstring(L"ShaderOverride"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderOverride"));
	for (i = lower; i != upper; i++) {
		id = i->first.c_str();

		LogInfo("[%S]\n", id);

		hash = GetIniHash(id, L"Hash", 0, &found);
		if (!found) {
			IniWarningW(L"Section missing Hash=\n - [%ls]\n", id);
			continue;
		}

		duplicate = !!G->shaders_d3d11.mShaderOverrideMap.count(hash);
		override = &G->shaders_d3d11.mShaderOverrideMap[hash];
		if (!duplicate)
			override->first_ini_section = id;

		check_shaderoverride_duplicates(duplicate, id, override, hash);

		override->depth_filter = GetIniEnumClass(id, L"depth_filter", DepthBufferFilter::NONE, nullptr, DepthBufferFilterNames);

		// Superior partner shader filtering that also supports a bound/unbound case
		override->filter_index = GetIniFloat(id, L"filter_index", FLT_MAX, nullptr);
		// Backup version not affected by ShaderRegex:
		override->backup_filter_index = override->filter_index;

		if (GetIniStringAndLog(id, L"model", 0, setting, MAX_PATH)) {
			wcstombs(override->model, setting, ARRAYSIZE(override->model));
			override->model[ARRAYSIZE(override->model) - 1] = '\0';
		}

		ParseCommandList(id, &override->command_list, &override->post_command_list, ShaderOverrideIniKeys);

		// For backwards compatibility with Nier Automata fix,
		// translate disable_scissor into an equivalent command list:
		disable_scissor = GetIniBool(id, L"disable_scissor", false, &found);
		if (found) {
			wstring ini_namespace;
			get_section_namespace(id, &ini_namespace);

			if (disable_scissor)
				ParseCommandListLine(id, L"run", L"builtincustomshaderdisablescissorclipping", nullptr, &override->command_list, &ini_namespace);
			else
				ParseCommandListLine(id, L"run", L"builtincustomshaderenablescissorclipping", nullptr, &override->command_list, &ini_namespace);
		}

		warn_deprecated_shaderoverride_options(id, override);
	}
	G->shaders_d3d11.shader_override_generation++;
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Oh C++, do you really not have a .split() in your standard library?
static std::vector<std::wstring> split_string(const std::wstring *str, wchar_t sep)
{
	std::wistringstream tokens(*str);
	std::wstring token;
	std::vector<std::wstring> list;

	while (std::getline(tokens, token, sep))
		list.push_back(token);

	return list;
}
static std::vector<std::string> split_string(const std::string *str, char sep)
{
	std::istringstream tokens(*str);
	std::string token;
	std::vector<std::string> list;

	while (std::getline(tokens, token, sep))
		list.push_back(token);

	return list;
}

template <typename T>
static std::set<T> vec_to_set(const std::vector<T> &v)
{
	return std::set<T>(v.begin(), v.end());
}

static uint32_t hash_ini_section(uint32_t hash, const wstring *sname)
{
	IniSectionVector *svec = nullptr;
	IniSectionVector::iterator entry;

	hash = crc32c_hw(hash, sname->c_str(), sname->size() * sizeof(wchar_t));

	GetIniSection(&svec, sname->c_str());
	for (entry = svec->begin(); entry < svec->end(); entry++) {
		hash = crc32c_hw(hash, entry->raw_line.c_str(), entry->raw_line.size() * sizeof(wchar_t));
	}

	return hash;
}

// List of keys in [ShaderRegex] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *ShaderRegexIniKeys[] = {
	L"shader_model",
	L"temps",
	L"filter_index",
	// L"type" =asm/hlsl? I'd rather not encourage autofixes on HLSL
	//         shaders, because there is too much potential for trouble
	nullptr
};
static bool parse_shader_regex_section_main(const std::wstring *section_id, ShaderRegexGroup *regex_group)
{
	std::string setting;
	std::vector<std::string> items;

	if (!GetIniStringAndLog(section_id->c_str(), L"shader_model", nullptr, &setting)) {
		IniWarningW(L"RegEx section missing shader_model\n - [%ls]\n", section_id->c_str());
		return false;
	}
	regex_group->shader_models = vec_to_set(split_string(&setting, ' '));

	if (GetIniStringAndLog(section_id->c_str(), L"temps", nullptr, &setting))
		regex_group->temp_regs = vec_to_set(split_string(&setting, ' '));

	regex_group->ini_section = *section_id;

	regex_group->filter_index = GetIniFloat(section_id->c_str(), L"filter_index", FLT_MAX, nullptr);

	ParseCommandList(section_id->c_str(), &regex_group->command_list, &regex_group->post_command_list, ShaderRegexIniKeys);
	return true;
}

static bool parse_shader_regex_section_pattern(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	ShaderRegexPattern *regex_pattern;
	std::wstring *wline;
	std::string aline, pattern;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		pattern.append(aline);
	}

	// We also want to show the final pattern used for the regex with all
	// the newlines, blank lines, initial whitespace and ini file comments
	// stripped, so that if there is a problem the user can see exactly
	// what we used. This will look ugly, but will make errors like missing
	// \n or \s+ easier to spot.
	LogInfo("--------- final pcre2 regex pattern used after ini parsing ---------\n");
	LogInfo("%s\n", pattern.c_str());
	LogInfo("--------------------------------------------------------------------\n");

	regex_pattern = &regex_group->patterns[*pattern_id];
	if (!regex_pattern->compile(&pattern))
		return false;

	if (regex_pattern->named_group_overlaps(regex_group->temp_regs)) {
		IniWarningW(L"Named capture group overlaps with temp regs!\n - [%ls]\n", section_id->c_str());
		return false;
	}

	// TODO: Also check for overlapping named capture groups between
	// patterns in a single regex group.

	// PCRE2_INFO_ALLOPTIONS reports the final compiled option set. Log it
	// after compilation so users can see what pcre2 actually settled on
	// (caseless, multiline, etc.) rather than what we requested.
	{
		uint32_t all_options = 0;
		if (regex_pattern->regex &&
				pcre2_pattern_info(regex_pattern->regex.get(), PCRE2_INFO_ALLOPTIONS, &all_options) == 0)
			LogInfoW(L"  final PCRE2 options for [%ls]: 0x%08x\n", section_id->c_str(), all_options);
	}

	return true;
}

static bool parse_shader_regex_section_declarations(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	std::wstring *wline;
	std::string aline;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		regex_group->declarations.push_back(aline);
	}

	return true;
}

static bool parse_shader_regex_section_replace(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	ShaderRegexPattern *regex_pattern;
	std::wstring *wline;
	std::string aline;

	try {
		regex_pattern = &regex_group->patterns.at(*pattern_id);
	} catch (std::out_of_range) {
		IniWarningW(L"Missing corresponding pattern section\n - [%ls]\n", section_id->c_str());
		return false;
	}

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		regex_pattern->replace.append(aline);
	}

	// Similar to above we want to see the final substitution string after
	// ini parsing, especially to help spot missing newlines. TODO: Add an
	// option to automatically add newlines after every ini line.
	LogInfo("--------- final pcre2 replace string used after ini parsing ---------\n");
	LogInfo("%s\n", regex_pattern->replace.c_str());
	LogInfo("---------------------------------------------------------------------\n");

	regex_pattern->do_replace = true;
	return true;
}

static ShaderRegexGroup* get_regex_group(std::wstring *regex_id, bool allow_creation)
{
	if (allow_creation)
		return &shader_regex_groups[*regex_id];

	try {
		return &shader_regex_groups.at(*regex_id);
	} catch (std::out_of_range) {
		IniWarningW(L"Missing section\n - [%ls]\n", regex_id->c_str());
		return nullptr;
	}
}

// Bo3b: 
//   If we have a bad parse, we could wind up with a dangling half-baked
//	 command list that would crash. Now also clearing them on error exit.
static void delete_regex_group(std::wstring* regex_id)
{
	ShaderRegexGroups::iterator i;

	i = shader_regex_groups.find(*regex_id);
	if (i != shader_regex_groups.end())
	{
		auto it = std::find(registered_command_lists.begin(), registered_command_lists.end(), &i->second.command_list);
		if (it != registered_command_lists.end())
			registered_command_lists.erase(it);
		it = std::find(registered_command_lists.begin(), registered_command_lists.end(), &i->second.post_command_list);
		if (it != registered_command_lists.end())
			registered_command_lists.erase(it);

		i->second.command_list.clear();
		i->second.post_command_list.clear();
	}
	shader_regex_groups.erase(i);
}

static void ParseShaderRegexSections()
{
	IniSections::iterator lower, upper, i;
	const std::wstring *section_id;
	std::wstring section_prefix, section_suffix;
	std::vector<std::wstring> subsection_names;
	ShaderRegexGroup *regex_group;
	ShaderRegexGroups::iterator j;
	size_t namespace_endpos = 0;
	uint32_t hash = 0;

	begin_shader_regex_compile_cache_reload();
	shader_regex_group_index.clear();
	shader_regex_groups.clear();

	// Hash any settings that may alter assembly or otherwise have an
	// effect on ShaderRegex to invalidate the cache if these change:
	hash = crc32c_hw(hash, &G->shaders.assemble_signature_comments, sizeof(G->shaders.assemble_signature_comments));
	hash = crc32c_hw(hash, &G->shaders.disassemble_undecipherable_custom_data, sizeof(G->shaders.disassemble_undecipherable_custom_data));
	hash = crc32c_hw(hash, &G->shaders.patch_cb_offsets, sizeof(G->shaders.patch_cb_offsets));

	lower = ini_sections.lower_bound(wstring(L"ShaderRegex"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderRegex"));
	for (i = lower; i != upper; i++) {
		section_id = &i->first;
		LogInfo("[%S]\n", section_id->c_str());

		hash = hash_ini_section(hash, section_id);

		// namespaced sections may have a dot in the namespace, so we
		// only split the string after the namespace text
		namespace_endpos = get_section_namespace_endpos(section_id->c_str());
		section_prefix = section_id->substr(0, namespace_endpos);
		section_suffix = section_id->substr(namespace_endpos);
		subsection_names = split_string(&section_suffix, L'.');
		if (subsection_names.size())
			subsection_names[0] = section_prefix + subsection_names[0];
		else
			subsection_names.push_back(section_prefix);

		regex_group = get_regex_group(&subsection_names[0], subsection_names.size() == 1);
		if (!regex_group)
			continue;

		switch (subsection_names.size()) {
			case 1:
				if (parse_shader_regex_section_main(section_id, regex_group))
					continue;
				break;
			case 2:
				if (!_wcsicmp(subsection_names[1].c_str(), L"Pattern")) {
					// TODO: Allow multiple patterns per regex group, but not before
					// our custom substitution logic is implemented to allow named capture
					// groups matched in one pattern to be substituted into another, and
					// ensure that identically named groups match in all patterns.
					//
					// Until then, the user will just have to write longer regex patterns
					// and substitutions to match everything they need in one go.
					if (parse_shader_regex_section_pattern(section_id, &subsection_names[1], regex_group))
						continue;
				} else if (!_wcsicmp(subsection_names[1].c_str(), L"InsertDeclarations")) {
					if (parse_shader_regex_section_declarations(section_id, &subsection_names[1], regex_group))
						continue;
				}
				break;
			case 3:
				if (!_wcsnicmp(subsection_names[1].c_str(), L"Pattern", 7)
				 && !_wcsicmp(subsection_names[2].c_str(), L"Replace")) {
					if (parse_shader_regex_section_replace(section_id, &subsection_names[1], regex_group))
						continue;
				}
				break;
		}


		// We delete the whole regex data structure if any of the subsections
		// are not present, or fail to parse or compile so that we don't end up
		// applying an incomplete regex to any shaders.
		IniWarningW(L"Disabling entire shader regex group\n - [%ls]\n", subsection_names[0].c_str());
		delete_regex_group(&subsection_names[0]);
	}
	finish_shader_regex_compile_cache_reload();

	// When we load ShaderRegex metadata from the cache we need to look up
	// the command lists and filter_index from the data structures. The
	// shader_regex_hash means we know the data structures should be
	// identical to when the shader was first cached, and since
	// shader_regex_groups is sorted the order should be the same too.
	// Copy pointers to each of the groups to a vector so we can look them
	// up directly without iterating over the map:
	shader_regex_hash = hash;
	LogInfo("ShaderRegex hash: %08x\n", shader_regex_hash);
	for (j = shader_regex_groups.begin(); j != shader_regex_groups.end(); j++)
		shader_regex_group_index.push_back(&j->second);

	// Background jobs match against this copy, never the groups above:
	publish_shader_regex_rules();
}

// For fuzzy matching instead of using hash. Using terms consistent
// with [Resource] section. TODO: Consider providing MS naming aliases.
// If any of these appear in a section that also contains a hash= the parser
// will issue an error, since hash is always a specific match they cannot be
// mixed. Macro so this can be included in multiple string lists.
#define TEXTURE_OVERRIDE_FUZZY_MATCHES \
	L"match_type", \
	L"match_usage", \
	L"match_bind_flags", \
	L"match_cpu_access_flags", \
	L"match_misc_flags", \
	L"match_byte_width", \
	L"match_stride", \
	L"match_mips", \
	L"match_format", \
	L"match_width", \
	L"match_height", \
	L"match_depth", \
	L"match_array", \
	L"match_msaa", \
	L"match_msaa_quality"

// These match the draw context, and may be used in conjunction with either
// hash or fuzzy description matching:
#define TEXTURE_OVERRIDE_DRAW_CALL_MATCHES \
	L"match_first_vertex", \
	L"match_first_index", \
	L"match_first_instance", \
	L"match_vertex_count", \
	L"match_index_count", \
	L"match_instance_count"

// List of keys in [TextureOverride] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *TextureOverrideIniKeys[] = {
	L"hash",
	L"format",
	L"width",
	L"height",
	L"width_multiply",
	L"height_multiply",
	L"override_byte_stride",
	L"override_vertex_count",
	L"uav_byte_stride",
	L"iteration",
	L"filter_index",
	L"expand_region_copy",
	L"deny_cpu_read",
	L"match_priority",
	TEXTURE_OVERRIDE_FUZZY_MATCHES,
	TEXTURE_OVERRIDE_DRAW_CALL_MATCHES,
	nullptr
};
// List of keys for fuzzy matching that cannot be used together with hash:
const wchar_t *TextureOverrideFuzzyMatchesIniKeys[] = {
	TEXTURE_OVERRIDE_FUZZY_MATCHES,
	nullptr
};

static void parse_fuzzy_numeric_match_expression_error(const wchar_t *text)
{
	IniWarningW(L"Unable to parse expression - must be in the simple form:\n"
	           "    [ operator ] value | field_name [ * field_name ] [ * multiplier ] [ / divider ]\n"
	           "    Parse error on text: \"%ls\"\n", text);
}

static bool parse_fuzzy_field_name(const wchar_t **ptr, FuzzyMatchOperandType *field_type)
{
	bool ret;

	// whitespace
	for (; **ptr == L' '; ++*ptr);

	if (!wcsncmp(*ptr, L"width", 5)) {
		*field_type = FuzzyMatchOperandType::WIDTH;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"height", 6)) {
		*field_type = FuzzyMatchOperandType::HEIGHT;
		*ptr += 6;
	} else if (!wcsncmp(*ptr, L"depth", 5)) {
		*field_type = FuzzyMatchOperandType::DEPTH;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"array", 5)) {
		*field_type = FuzzyMatchOperandType::ARRAY;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"res_width", 9)) {
		*field_type = FuzzyMatchOperandType::RES_WIDTH;
		*ptr += 9;
	} else if (!wcsncmp(*ptr, L"res_height", 10)) {
		*field_type = FuzzyMatchOperandType::RES_HEIGHT;
		*ptr += 10;
	}

	// Check field name terminated by whitespace
	ret = (**ptr == L'\0' || **ptr == L' ');

	// whitespace
	for (; **ptr == L' '; ++*ptr);

	return ret;
}

static void parse_fuzzy_numeric_match_expression(const wchar_t *setting, FuzzyMatch *matcher)
{
	const wchar_t *ptr = setting;
	int ret, len;

	// For now we're just supporting fairly simple expressions in the form:
	//
	//   [ operator ] ( value | ( field_name [ * multiplier ] [ / divider ] ) )
	//
	//     operator   =   "=" | "!" | "<" | ">" | "<=" | ">="
	//     field_name =   "width" | "height" | "depth" | "array" | "res_width" | "res_height"
	//     value, multiplier and divider are integers.
	//
	// That should be enough to match most things we need, including aspect
	// ratios, downsampled resources, etc. We can add a full expression
	// parser later if we really want.

	// operator. Make sure to check <= before < because of overlapping prefix:
	if (!wcsncmp(ptr, L"<=", 2)) {
		matcher->op = FuzzyMatchOp::LESS_EQUAL;
		ptr += 2;
	} else if (!wcsncmp(ptr, L">=", 2)) {
		matcher->op = FuzzyMatchOp::GREATER_EQUAL;
		ptr += 2;
	} else if (!wcsncmp(ptr, L"=", 1)) {
		matcher->op = FuzzyMatchOp::EQUAL;
		ptr++;
	} else if (!wcsncmp(ptr, L"!", 1)) {
		matcher->op = FuzzyMatchOp::NOT_EQUAL;
		ptr++;
	} else if (!wcsncmp(ptr, L"<", 1)) {
		matcher->op = FuzzyMatchOp::LESS;
		ptr++;
	} else if (!wcsncmp(ptr, L">", 1)) {
		matcher->op = FuzzyMatchOp::GREATER;
		ptr++;
	} else {
		matcher->op = FuzzyMatchOp::EQUAL;
	}

	// whitespace
	for (; *ptr == L' '; ptr++);

	// Try parsing remaining string as integer. Has to reach end of string.
	ret = swscanf_s(ptr, L"%u%n", &matcher->val, &len);
	if (ret != 0 && ret != EOF && len == wcslen(ptr))
		return;

	// field_name
	if (!parse_fuzzy_field_name(&ptr, &matcher->rhs_type1))
		return parse_fuzzy_numeric_match_expression_error(ptr);

	// numerator
	if (*ptr == L'*') {
		ret = swscanf_s(++ptr, L"%u%n", &matcher->numerator, &len);
		if (ret != 0 && ret != EOF) {
			ptr += len;
		} else {
			// No numerator (yet?). Check for 2nd named field? In
			// RE7: 'match_byte_width = res_width * res_height'
			if (!parse_fuzzy_field_name(&ptr, &matcher->rhs_type2))
				return parse_fuzzy_numeric_match_expression_error(ptr);

			// numerator?
			if (*ptr == L'*') {
				ret = swscanf_s(++ptr, L"%u%n", &matcher->numerator, &len);
				if (ret == 0 || ret == EOF)
					return parse_fuzzy_numeric_match_expression_error(ptr);
				ptr += len;
			}
		}
	}

	// whitespace
	for (; *ptr == L' '; ptr++);

	// denominator
	if (*ptr == L'/') {
		ret = swscanf_s(++ptr, L"%u%n", &matcher->denominator, &len);
		if (ret == 0 || ret == EOF)
			return parse_fuzzy_numeric_match_expression_error(ptr);
		if (matcher->denominator == 0) {
			matcher->denominator = 1;
			IniWarningW(L"Denominator is zero: %ls\n", ptr);
			return;
		}
		ptr += len;
	}

	if (*ptr)
		return parse_fuzzy_numeric_match_expression_error(ptr);
}

static void parse_texture_override_common(const wchar_t *id, TextureOverride *override, bool register_command_lists)
{
	std::optional<AccumulatedPhaseTimer::Slice> getters_slice;
	getters_slice.emplace(reload_sub_timers.texture_override_getters);
	wchar_t setting[MAX_PATH];
	bool found;

	// Priority can be used for both fuzzy resource description matching
	// and draw context matching. It can also indicate that a duplicate
	// hash is intentional, since it defines an order between the sections.
	override->priority = GetIniInt(id, L"match_priority", 0, &found);
	if (found)
		override->has_match_priority = true;

	override->format = GetIniInt(id, L"Format", -1, nullptr);
	override->width = GetIniInt(id, L"Width", -1, nullptr);
	override->height = GetIniInt(id, L"Height", -1, nullptr);
	override->width_multiply = GetIniFloat(id, L"width_multiply", 1.0f, nullptr);
	override->height_multiply = GetIniFloat(id, L"height_multiply", 1.0f, nullptr);

	if (G->resources.allow_buffer_resize) 
	{
		// Handle buffer resize aka vertex limit raise feature.
		int override_vertex_count = GetIniInt(id, L"override_vertex_count", -1, &found);
		if (override_vertex_count > 0) {
			// Ensure that stride is specified.
			const int override_byte_stride = GetIniInt(id, L"override_byte_stride", -1, nullptr);
			if (override_byte_stride <= 0) {
				LogOverlayW(LOG_DIRE, L"Failed to detect stride for override_vertex_count=%d, please set override_byte_stride!\n - [%ls]\n", override_vertex_count, override->ini_section.c_str());
				return;
			}
			// Override buffer size according to section params.
			override->override_byte_width = override_byte_stride * override_vertex_count;

			// Handle UAV resize
			const int uav_byte_stride = GetIniInt(id, L"uav_byte_stride", -1, &found);
			if (uav_byte_stride > 0) {
				// Use StructureByteStride override (useful when actual buffer stride is different from the one declared by a game)
				override->override_num_elements = override_vertex_count * override_byte_stride / uav_byte_stride;
			} else {
				// Use VertexCount override
				override->override_num_elements = override_vertex_count;
			}
		} else if (wcsstr(override->ini_section.c_str(), L"VertexLimitRaise") != 0) {
			// Fall back to ~8MB buffer to mimic original GIMI behaviour if `VertexLimitRaise` keyword is found in the section header.
			override->override_byte_width = 8800000;
		} else {
			// Do not override original buffer size.
			override->override_byte_width = -1;
		}
	}
	
	if (GetIniString(id, L"Iteration", 0, setting, MAX_PATH))
	{
		// TODO: This supports more iterations than the
		// ShaderOverride iteration parameter, and it's not
		// clear why there is a difference. This seems like the
		// better way, but should change it to use my list
		// parsing code rather than hard coding a maximum of 10
		// supported iterations.
		override->iterations.clear();
		override->iterations.push_back(0);
		int id[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		swscanf_s(setting, L"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", id + 0, id + 1, id + 2, id + 3, id + 4, id + 5, id + 6, id + 7, id + 8, id + 9);
		for (int j = 0; j < 10; ++j)
		{
			if (id[j] <= 0) break;
			override->iterations.push_back(id[j]);
			LogInfo("  Iteration=%d\n", id[j]);
		}
	}

	override->filter_index = GetIniFloat(id, L"filter_index", FLT_MAX, nullptr);

	override->expand_region_copy = GetIniBool(id, L"expand_region_copy", false, nullptr);
	override->deny_cpu_read = GetIniBool(id, L"deny_cpu_read", false, nullptr);

	// Draw call context matching:
	if (GetIniStringAndLog(id, L"match_first_vertex", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_first_vertex);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_first_index", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_first_index);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_first_instance", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_first_instance);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_vertex_count", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_vertex_count);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_index_count", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_index_count);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_instance_count", 0, setting, MAX_PATH)) {
		parse_fuzzy_numeric_match_expression(setting, &override->match_instance_count);
		override->has_draw_context_match = true;
	}

	getters_slice.reset();

	AccumulatedPhaseTimer::Slice command_list_slice(reload_sub_timers.texture_override_command_list);
	ParseCommandList(id, &override->command_list, &override->post_command_list, TextureOverrideIniKeys, register_command_lists);
}

static bool texture_override_section_has_fuzzy_match_keys(const wchar_t *section)
{
	int i;

	for (i = 0; TextureOverrideFuzzyMatchesIniKeys[i]; i++) {
		if (IniHasKey(section, TextureOverrideFuzzyMatchesIniKeys[i]))
			return true;
	}

	return false;
}

template <class T>
static bool parse_masked_flags_field(const wstring setting, unsigned *val, unsigned *mask,
		EnumName_t<const wchar_t *, T> const *enum_names)
{
	std::vector<std::wstring> tokens;
	std::wstring token;
	int ret, len1, len2;
	unsigned i;
	bool use_mask = false;
	bool set;
	unsigned tmp;

	// Allow empty strings and 0 to indicate it matches 0 / 0xffffffff:
	if (!setting.size() || !setting.compare(L"0")) {
		*val = 0;
		*mask = 0xffffffff;
		LogInfo("    Using: 0x%08x / 0x%08x\n", *val, *mask);
		return true;
	}

	// Try parsing the field as a hex string with an optional mask:
	ret = swscanf_s(setting.c_str(), L"0x%x%n / 0x%x%n", val, &len1, mask, &len2);
	if (ret != 0 && ret != EOF && (len1 == setting.length() || len2 == setting.length())) {
		if (ret == 2)
			*mask = 0xffffffff;
		LogInfo("    Using: 0x%08x / 0x%08x\n", *val, *mask);
		return true;
	}

	tokens = split_string(&setting, L' ');
	*val = 0;
	*mask = 0;

	for (i = 0; i < tokens.size(); i++) {
		if (tokens[i][0] == L'+') {
			token = tokens[i].substr(1);
			use_mask = true;
			set = true;
		} else if (tokens[i][0] == L'-') {
			token = tokens[i].substr(1);
			use_mask = true;
			set = false;
		} else {
			token = tokens[i];
			set = true;
		}

		tmp = (unsigned)lookup_enum_val<const wchar_t*, T>
			(enum_names, token.c_str(), (T)0);

		if (!tmp) {
			IniWarningW(L"Invalid flag %ls\n", token.c_str());
			return false;
		}

		if ((*mask & tmp) == tmp) {
			IniWarningW(L"Duplicate flag %ls\n", token.c_str());
			return false;
		}

		*mask |= tmp;
		if (set)
			*val |= tmp;
	}

	if (!use_mask)
		*mask = 0xffffffff;
	LogInfo("    Using: 0x%08x / 0x%08x\n", *val, *mask);

	return true;
}

static void parse_texture_override_fuzzy_match(const wchar_t *section)
{
	FuzzyMatchResourceDesc *fuzzy;
	wchar_t setting[MAX_PATH];
	bool found;
	int ival;

	fuzzy = new FuzzyMatchResourceDesc(section);

	ival = GetIniEnum(section, L"match_type",
			D3D11_RESOURCE_DIMENSION_UNKNOWN, &found,
			L"D3D11_RESOURCE_DIMENSION_", ResourceDimensions,
			ARRAYSIZE(ResourceDimensions), 1);
	fuzzy->set_resource_type((D3D11_RESOURCE_DIMENSION)ival);

	// We always use match_usage=default if it is not explicitly specified,
	// since forcing the stereo mode doesn't make much sense for other
	// usage types and forcing immutable resources to mono/stereo is
	// suspected, though not confirmed of possibly contributing to some
	// driver crashes, and this shouldn't hurt if that is not the case:
	// https://forums.geforce.com/default/topic/1029242/3d-vision/mass-effect-andromeda-100-plus-10-3d-vision-ready-fix/post/5279617/#5279617
	//
	// If someone needs to match a different usage type they can always
	// explicitly specify it, or match by hash.
	ival = GetIniEnum(section, L"match_usage",
			D3D11_USAGE_DEFAULT, &found, L"D3D11_USAGE_",
			ResourceUsage, ARRAYSIZE(ResourceUsage), 0);
	fuzzy->Usage.op = FuzzyMatchOp::EQUAL;
	fuzzy->Usage.val = ival;

	// Flags
	if (GetIniStringAndLog(section, L"match_bind_flags", 0, setting, MAX_PATH)) {
		if (parse_masked_flags_field(setting, &fuzzy->BindFlags.val, &fuzzy->BindFlags.mask, CustomResourceBindFlagNames)) {
			fuzzy->BindFlags.op = FuzzyMatchOp::EQUAL;
		}
	}
	if (GetIniStringAndLog(section, L"match_cpu_access_flags", 0, setting, MAX_PATH)) {
		if (parse_masked_flags_field(setting, &fuzzy->CPUAccessFlags.val, &fuzzy->CPUAccessFlags.mask, ResourceCPUAccessFlagNames)) {
			fuzzy->CPUAccessFlags.op = FuzzyMatchOp::EQUAL;
		}
	}
	if (GetIniStringAndLog(section, L"match_misc_flags", 0, setting, MAX_PATH)) {
		if (parse_masked_flags_field(setting, &fuzzy->MiscFlags.val, &fuzzy->MiscFlags.mask, ResourceMiscFlagNames)) {
			fuzzy->MiscFlags.op = FuzzyMatchOp::EQUAL;
		}
	}

	// Format string
	if (GetIniStringAndLog(section, L"match_format", 0, setting, MAX_PATH)) {
		fuzzy->Format.val = ParseFormatString(setting, true);
		if (fuzzy->Format.val == (DXGI_FORMAT)-1)
			IniWarningW(L"Unknown format \"%ls\"\n", setting);
		else
			fuzzy->Format.op = FuzzyMatchOp::EQUAL;
	}

	// Simple numeric expressions:
	if (GetIniStringAndLog(section, L"match_byte_width", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->ByteWidth);
	if (GetIniStringAndLog(section, L"match_stride", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->StructureByteStride);
	if (GetIniStringAndLog(section, L"match_mips", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->MipLevels);
	if (GetIniStringAndLog(section, L"match_width", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->Width);
	if (GetIniStringAndLog(section, L"match_height", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->Height);
	if (GetIniStringAndLog(section, L"match_depth", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->Depth);
	if (GetIniStringAndLog(section, L"match_array", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->ArraySize);
	if (GetIniStringAndLog(section, L"match_msaa", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->SampleDesc_Count);
	if (GetIniStringAndLog(section, L"match_msaa_quality", 0, setting, MAX_PATH))
		parse_fuzzy_numeric_match_expression(setting, &fuzzy->SampleDesc_Quality);

	if (!fuzzy->update_types_matched()) {
		IniWarningW(L"Section can never match any resources\n - [%ls]\n", section);
		delete fuzzy;
		return;
	}

	parse_texture_override_common(section, fuzzy->texture_override, true);

	if (!G->shaders_d3d11.mFuzzyTextureOverrides.insert(std::shared_ptr<FuzzyMatchResourceDesc>(fuzzy)).second) {
		IniWarning("BUG: Unexpected error inserting fuzzy texture override\n");
		DoubleBeepExit();
	}
}

static void warn_if_duplicate_texture_hash(TextureOverride *override, uint32_t hash)
{
	TextureOverrideMap::iterator i;
	TextureOverrideList::iterator j;

	if (override->has_draw_context_match || override->has_match_priority)
		return;

	i = lookup_textureoverride(hash);
	if (i == G->shaders_d3d11.mTextureOverrideMap.end())
		return;

	for (j = i->second.begin(); j != i->second.end(); j++) {
		if (&(*j) == override)
			continue;

		// Duplicate hashes are permitted (or at least not warned about) for:
		// 1. Fuzzy resource description matching (no hash - will have bailed above)
		// 2. Draw context matching
		// 3. Whenever a match_priority has been specified
		if (j->has_draw_context_match || j->has_match_priority)
			continue;

		IniWarningW(L"Possible Mod Conflict: Duplicate TextureOverride hash=%08lx\n"
			   "[%ls]\n"
			   "[%ls]\n"
			   "If this is intentional, add a match_priority=n to suppress warning and disambiguate order\n",
			   hash, j->ini_section.c_str(), override->ini_section.c_str());
	}
}

static void index_byte_width_override(TextureOverride* override, uint32_t hash, map<uint32_t, int>& max_byte_width_map)
{
	map<uint32_t, int>::iterator max_byte_width;

	max_byte_width = max_byte_width_map.find(hash);
	if (max_byte_width == max_byte_width_map.end() || max_byte_width->second < override->override_byte_width) {
		max_byte_width_map[hash] = override->override_byte_width;
	}
}

static void update_byte_width_overrides(map<uint32_t, int>& max_byte_width_map)
{
	map<uint32_t, int>::iterator max_byte_width;

	TextureOverrideMap::iterator i;
	TextureOverrideList::iterator j;
	TextureOverride* t;

	for (max_byte_width = max_byte_width_map.begin(); max_byte_width != max_byte_width_map.end(); max_byte_width++) {
		//IniWarningW(L"Evaluated target size for %08lx buffer: %d", max_byte_width->first, max_byte_width->second);

		i = lookup_textureoverride(max_byte_width->first);

		if (i == G->shaders_d3d11.mTextureOverrideMap.end())
			return;

		for (j = i->second.begin(); j != i->second.end(); j++) {
			t = &(*j);
			if (t->override_byte_width < max_byte_width->second) {
				//IniWarningW(L"Updated target size for %08lx buffer: %d -> %d\n - [%ls]\n", max_byte_width->first, t->override_byte_width, max_byte_width->second, t->ini_section.c_str());
				t->override_byte_width = max_byte_width->second;
			}
			//else {
			//	IniWarningW(L"Skipped target size update for %08lx buffer (%d -> %d)!\n - [%ls]\n", max_byte_width->first, t->override_byte_width, max_byte_width->second, t->ini_section.c_str());
			//}
		}
	}
}

static void ParseTextureOverrideSections()
{
	IniSections::iterator lower, upper, i;
	const wchar_t *id;
	TextureOverride *override;
	uint32_t hash;
	bool found;
	map<uint32_t, int> max_byte_width_map;

	// Lock entire routine, this can be re-inited.  These shaderoverrides
	// are unlikely to be changing much, but for consistency.
	//  We actually already lock the entire config reload, so this is redundant -DSS
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	G->shaders_d3d11.mTextureOverrideMap.clear();
	G->shaders_d3d11.mFuzzyTextureOverrides.clear();
	InvalidateTextureOverrideCandidates();

	lower = ini_sections.lower_bound(wstring(L"TextureOverride"));
	upper = prefix_upper_bound(ini_sections, wstring(L"TextureOverride"));

	for (i = lower; i != upper; i++) {
		id = i->first.c_str();

		LogInfo("[%S]\n", id);

		bool has_fuzzy_match_keys;
		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_hash);
			hash = (uint32_t)GetIniHash(id, L"Hash", 0, &found);
			has_fuzzy_match_keys = texture_override_section_has_fuzzy_match_keys(id);
		}
		if (!found) {
			if (has_fuzzy_match_keys) {
				parse_texture_override_fuzzy_match(id);
				continue;
			}

			IniWarningW(L"Section missing Hash= or valid match options\n - [%ls]\n", id);
			continue;
		}

		if (has_fuzzy_match_keys)
			IniWarningW(L"Cannot use hash= and match options together!\n - [%ls]\n", id);

		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);
			G->shaders_d3d11.mTextureOverrideMap[hash].emplace_back(); // C++ gotcha: invalidates pointers into the vector
			override = &G->shaders_d3d11.mTextureOverrideMap[hash].back();
			override->ini_section = id;
		}

		// Important that we do *not* register the command lists yet:
		parse_texture_override_common(id, override, false);

		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);

			// Warn if same hash is used two or more times in sections that do not have a draw context match or match_priority:
			warn_if_duplicate_texture_hash(override, hash);

			// Record the largest `override_byte_width` value for the hash.
			if (override->override_byte_width != -1) {
				index_byte_width_override(override, hash, max_byte_width_map);
			}
		}
	}

	AccumulatedPhaseTimer::Slice finish_slice(reload_sub_timers.texture_override_finish);

	// Apply the largest per-hash buffer size overridesto all relevant TextureOverride sections.
	update_byte_width_overrides(max_byte_width_map);

	for (auto &tolkv : G->shaders_d3d11.mTextureOverrideMap) {
		// Sort the TextureOverride sections sharing the same hash to
		// ensure we get consistent results when processing them.
		// TextureOverrideLess will sort by priority first and ini
		// section name second. We can't use a std::set to keep this
		// sorted, because std::set makes it const, but the
		// TextureOverride will be mutated later and that just becomes
		// a horrible mess. We could do a more efficient insertion
		// sort, but given this cost is only paid on launch and config
		// reload I'd rather keep the sorting down here at the end:
		std::sort(tolkv.second.begin(), tolkv.second.end(), TextureOverrideLess);

		// We cannot register the non-fuzzy TextureOverride command
		// lists automatically when parsing them like we do for other
		// command lists, because the command lists will move around in
		// memory as more TextureOverride sections are added to the
		// vector, and again when the vector is sorted... Thanks C++
		//
		// Might be worthwhile considering changing the data structure
		// to hold pointers so it can rearrange the pointers however it
		// likes without changing the TextureOverrides they point to,
		// similar to how the CommandList data structures work.
		for (TextureOverride &to : tolkv.second) {
			registered_command_lists.push_back(&to.command_list);
			registered_command_lists.push_back(&to.post_command_list);
		}
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476088(v=vs.85).aspx
static const wchar_t *BlendOPs[] = {
	L"",
	L"ADD",
	L"SUBTRACT",
	L"REV_SUBTRACT",
	L"MIN",
	L"MAX",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476086(v=vs.85).aspx
static const wchar_t *BlendFactors[] = {
	L"",
	L"ZERO",
	L"ONE",
	L"SRC_COLOR",
	L"INV_SRC_COLOR",
	L"SRC_ALPHA",
	L"INV_SRC_ALPHA",
	L"DEST_ALPHA",
	L"INV_DEST_ALPHA",
	L"DEST_COLOR",
	L"INV_DEST_COLOR",
	L"SRC_ALPHA_SAT",
	L"",
	L"",
	L"BLEND_FACTOR",
	L"INV_BLEND_FACTOR",
	L"SRC1_COLOR",
	L"INV_SRC1_COLOR",
	L"SRC1_ALPHA",
	L"INV_SRC1_ALPHA",
};

static void ParseBlendOp(wchar_t *key, wchar_t *val, D3D11_BLEND_OP *op, D3D11_BLEND *src, D3D11_BLEND *dst)
{
	wchar_t op_buf[32], src_buf[32], dst_buf[32];
	int i;

	i = swscanf_s(val, L"%s %s %s",
			op_buf, (unsigned)ARRAYSIZE(op_buf),
			src_buf, (unsigned)ARRAYSIZE(src_buf),
			dst_buf, (unsigned)ARRAYSIZE(dst_buf));
	if (i != 3) {
		IniWarningW(L"Unrecognised %ls=%ls\n", key, val);
		return;
	}

	try {
		*op = (D3D11_BLEND_OP)ParseEnum(op_buf, L"D3D11_BLEND_OP_", BlendOPs, ARRAYSIZE(BlendOPs), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend operation %ls\n", op_buf);
	}

	try {
		*src = (D3D11_BLEND)ParseEnum(src_buf, L"D3D11_BLEND_", BlendFactors, ARRAYSIZE(BlendFactors), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend source factor %ls\n", src_buf);
	}

	try {
		*dst = (D3D11_BLEND)ParseEnum(dst_buf, L"D3D11_BLEND_", BlendFactors, ARRAYSIZE(BlendFactors), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend destination factor %ls\n", dst_buf);
	}
}

static bool ParseBlendRenderTarget(
		D3D11_RENDER_TARGET_BLEND_DESC *desc,
		D3D11_RENDER_TARGET_BLEND_DESC *mask,
		const wchar_t *section, int index)
{
	wchar_t setting[MAX_PATH];
	bool override = false;
	wchar_t key[32];
	bool found;

	wcscpy(key, L"blend");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"blend[%i]", index);
	if (GetIniStringAndLog(section, key, 0, setting, MAX_PATH)) {
		override = true;

		// Special value to disable blending:
		if (!_wcsicmp(setting, L"disable")) {
			desc->BlendEnable = false;
			mask->BlendEnable = 0;
			return true;
		}

		ParseBlendOp(key, setting,
				&desc->BlendOp,
				&desc->SrcBlend,
				&desc->DestBlend);
		mask->BlendOp = (D3D11_BLEND_OP)0;
		mask->SrcBlend = (D3D11_BLEND)0;
		mask->DestBlend = (D3D11_BLEND)0;
	}

	wcscpy(key, L"alpha");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"alpha[%i]", index);
	if (GetIniStringAndLog(section, key, 0, setting, MAX_PATH)) {
		override = true;
		ParseBlendOp(key, setting,
				&desc->BlendOpAlpha,
				&desc->SrcBlendAlpha,
				&desc->DestBlendAlpha);
		mask->BlendOpAlpha = (D3D11_BLEND_OP)0;
		mask->SrcBlendAlpha = (D3D11_BLEND)0;
		mask->DestBlendAlpha = (D3D11_BLEND)0;
	}

	wcscpy(key, L"mask");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"mask[%i]", index);
	desc->RenderTargetWriteMask = GetIniHexString(section, key, D3D11_COLOR_WRITE_ENABLE_ALL, &found);
	if (found) {
		override = true;
		mask->RenderTargetWriteMask = 0;
	}

	if (override) {
		desc->BlendEnable = true;
		mask->BlendEnable = 0;
	}

	return override;
}

static void ParseBlendState(CustomShader *shader, const wchar_t *section)
{
	D3D11_BLEND_DESC *desc = &shader->blend_desc;
	D3D11_BLEND_DESC *mask = &shader->blend_mask;
	wchar_t key[32];
	int i;
	bool found;

	memset(desc, 0, sizeof(D3D11_BLEND_DESC));
	memset(mask, 0xff, sizeof(D3D11_BLEND_DESC));

	// Set a default blend state for any missing values:
	desc->IndependentBlendEnable = false;
	desc->RenderTarget[0].BlendEnable = false;
	desc->RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	desc->RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
	desc->RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	desc->RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	desc->RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
	desc->RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	desc->RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	// Any blend states that are specified without a render target index
	// are propagated to all render targets:
	if (ParseBlendRenderTarget(&desc->RenderTarget[0], &mask->RenderTarget[0], section, -1))
		shader->blend_override = 1;
	for (i = 1; i < 8; i++) {
		memcpy(&desc->RenderTarget[i], &desc->RenderTarget[0], sizeof(D3D11_RENDER_TARGET_BLEND_DESC));
		memcpy(&mask->RenderTarget[i], &mask->RenderTarget[0], sizeof(D3D11_RENDER_TARGET_BLEND_DESC));
	}

	// We check all render targets again with the [%i] syntax. We do the
	// first one again since the last time was for default, while this is
	// for the specific target:
	for (i = 0; i < 8; i++) {
		if (ParseBlendRenderTarget(&desc->RenderTarget[i], &mask->RenderTarget[i], section, i)) {
			shader->blend_override = 1;
			desc->IndependentBlendEnable = true;
			mask->IndependentBlendEnable = 0;
		}
	}

	desc->AlphaToCoverageEnable = GetIniBool(section, L"alpha_to_coverage", false, &found);
	if (found) {
		shader->blend_override = 1;
		mask->AlphaToCoverageEnable = 0;
	}

	for (i = 0; i < 4; i++) {
		swprintf_s(key, ARRAYSIZE(key), L"blend_factor[%i]", i);
		shader->blend_factor[i] = GetIniFloat(section, key, 0.0f, &found);
		if (found) {
			shader->blend_override = 1;
			shader->blend_factor_merge_mask[i] = 0;
		}
	}

	shader->blend_sample_mask = GetIniHexString(section, L"sample_mask", 0xffffffff, &found);
	if (found) {
		shader->blend_override = 1;
		shader->blend_sample_mask_merge_mask = 0;
	}

	if (GetIniBool(section, L"blend_state_merge", false, nullptr))
		shader->blend_override = 2;
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476113(v=vs.85).aspx
static const wchar_t *DepthWriteMasks[] = {
	L"ZERO",
	L"ALL",
};


// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476101(v=vs.85).aspx
static const wchar_t *ComparisonFuncs[] = {
	L"",
	L"NEVER",
	L"LESS",
	L"EQUAL",
	L"LESS_EQUAL",
	L"GREATER",
	L"NOT_EQUAL",
	L"GREATER_EQUAL",
	L"ALWAYS",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476219(v=vs.85).aspx
static const wchar_t *StencilOps[] = {
	L"",
	L"KEEP",
	L"ZERO",
	L"REPLACE",
	L"INCR_SAT",
	L"DECR_SAT",
	L"INVERT",
	L"INCR",
	L"DECR",
};

static void ParseStencilOp(wchar_t *key, wchar_t *val, D3D11_DEPTH_STENCILOP_DESC *desc)
{
	wchar_t func_buf[32], both_pass_buf[32], depth_fail_buf[32], stencil_fail_buf[32];
	int i;

	i = swscanf_s(val, L"%s %s %s %s",
			func_buf, (unsigned)ARRAYSIZE(func_buf),
			both_pass_buf, (unsigned)ARRAYSIZE(both_pass_buf),
			depth_fail_buf, (unsigned)ARRAYSIZE(depth_fail_buf),
			stencil_fail_buf, (unsigned)ARRAYSIZE(stencil_fail_buf));
	if (i != 4) {
		IniWarningW(L"Unrecognised %ls=%ls\n", key, val);
		return;
	}

	try {
		desc->StencilFunc = (D3D11_COMPARISON_FUNC)ParseEnum(func_buf, L"D3D11_COMPARISON_", ComparisonFuncs, ARRAYSIZE(ComparisonFuncs), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil function %ls\n", func_buf);
	}

	try {
		desc->StencilPassOp = (D3D11_STENCIL_OP)ParseEnum(both_pass_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil + depth pass operation %ls\n", both_pass_buf);
	}

	try {
		desc->StencilDepthFailOp = (D3D11_STENCIL_OP)ParseEnum(depth_fail_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil pass / depth fail operation %ls\n", depth_fail_buf);
	}

	try {
		desc->StencilFailOp = (D3D11_STENCIL_OP)ParseEnum(stencil_fail_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil fail operation %ls\n", stencil_fail_buf);
	}
}

static void ParseDepthStencilState(CustomShader *shader, const wchar_t *section)
{
	D3D11_DEPTH_STENCIL_DESC *desc = &shader->depth_stencil_desc;
	D3D11_DEPTH_STENCIL_DESC *mask = &shader->depth_stencil_mask;
	wchar_t setting[MAX_PATH];
	wchar_t key[32];
	bool found;

	memset(desc, 0, sizeof(D3D11_DEPTH_STENCIL_DESC));
	memset(mask, 0xff, sizeof(D3D11_DEPTH_STENCIL_DESC));

	// Set a default stencil state for any missing values:
	desc->StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
	desc->StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
	desc->FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
	desc->FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
	desc->FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;

	desc->DepthEnable = GetIniBool(section, L"depth_enable", true, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthEnable = 0;
	}

	desc->DepthWriteMask = (D3D11_DEPTH_WRITE_MASK)GetIniEnum(section, L"depth_write_mask", D3D11_DEPTH_WRITE_MASK_ALL, &found,
			L"D3D11_DEPTH_WRITE_MASK_", DepthWriteMasks, ARRAYSIZE(DepthWriteMasks), 0);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthWriteMask = (D3D11_DEPTH_WRITE_MASK)0;
	}

	desc->DepthFunc = (D3D11_COMPARISON_FUNC)GetIniEnum(section, L"depth_func", D3D11_COMPARISON_LESS, &found,
			L"D3D11_COMPARISON_", ComparisonFuncs, ARRAYSIZE(ComparisonFuncs), 1);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthFunc = (D3D11_COMPARISON_FUNC)0;
	}

	desc->StencilEnable = GetIniBool(section, L"stencil_enable", false, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilEnable = 0;
	}

	desc->StencilReadMask = GetIniHexString(section, L"stencil_read_mask", D3D11_DEFAULT_STENCIL_READ_MASK, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilReadMask = 0;
	}

	desc->StencilWriteMask = GetIniHexString(section, L"stencil_write_mask", D3D11_DEFAULT_STENCIL_WRITE_MASK, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilWriteMask = 0;
	}

	if (GetIniStringAndLog(section, L"stencil_front", 0, setting, MAX_PATH)) {
		shader->depth_stencil_override = 1;
		ParseStencilOp(key, setting, &desc->FrontFace);
		memset(&mask->FrontFace, 0, sizeof(D3D11_DEPTH_STENCILOP_DESC));
	}

	if (GetIniStringAndLog(section, L"stencil_back", 0, setting, MAX_PATH)) {
		shader->depth_stencil_override = 1;
		ParseStencilOp(key, setting, &desc->BackFace);
		memset(&mask->BackFace, 0, sizeof(D3D11_DEPTH_STENCILOP_DESC));
	}

	shader->stencil_ref = GetIniInt(section, L"stencil_ref", 0, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		shader->stencil_ref_mask = 0;
	}

	if (GetIniBool(section, L"depth_stencil_state_merge", false, nullptr))
		shader->depth_stencil_override = 2;
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476131(v=vs.85).aspx
static const wchar_t *FillModes[] = {
	L"",
	L"",
	L"WIREFRAME",
	L"SOLID",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476108(v=vs.85).aspx
static const wchar_t *CullModes[] = {
	L"",
	L"NONE",
	L"FRONT",
	L"BACK",
};

// Actually a bool
static const wchar_t *FrontDirection[] = {
	L"Clockwise",
	L"CounterClockwise",
};

static void ParseRSState(CustomShader *shader, const wchar_t *section)
{
	D3D11_RASTERIZER_DESC *desc = &shader->rs_desc;
	D3D11_RASTERIZER_DESC *mask = &shader->rs_mask;
	bool found;

	memset(mask, 0xff, sizeof(D3D11_RASTERIZER_DESC));

	desc->FillMode = (D3D11_FILL_MODE)GetIniEnum(section, L"fill", D3D11_FILL_SOLID, &found,
			L"D3D11_FILL_", FillModes, ARRAYSIZE(FillModes), 2);
	if (found) {
		shader->rs_override = 1;
		mask->FillMode = (D3D11_FILL_MODE)0;
	}

	desc->CullMode = (D3D11_CULL_MODE)GetIniEnum(section, L"cull", D3D11_CULL_BACK, &found,
			L"D3D11_CULL_", CullModes, ARRAYSIZE(CullModes), 1);
	if (found) {
		shader->rs_override = 1;
		mask->CullMode = (D3D11_CULL_MODE)0;
	}

	desc->FrontCounterClockwise = (BOOL)GetIniEnum(section, L"front", 0, &found,
			nullptr, FrontDirection, ARRAYSIZE(FrontDirection), 0);
	if (found) {
		shader->rs_override = 1;
		mask->FrontCounterClockwise = 0;
	}

	desc->DepthBias = GetIniInt(section, L"depth_bias", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthBias = 0;
	}

	desc->DepthBiasClamp = GetIniFloat(section, L"depth_bias_clamp", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthBiasClamp = 0;
	}

	desc->SlopeScaledDepthBias = GetIniFloat(section, L"slope_scaled_depth_bias", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->SlopeScaledDepthBias = 0;
	}

	desc->DepthClipEnable = GetIniBool(section, L"depth_clip_enable", true, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthClipEnable = 0;
	}

	desc->ScissorEnable = GetIniBool(section, L"scissor_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->ScissorEnable = 0;
	}

	desc->MultisampleEnable = GetIniBool(section, L"multisample_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->MultisampleEnable = 0;
	}

	desc->AntialiasedLineEnable = GetIniBool(section, L"antialiased_line_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->AntialiasedLineEnable = 0;
	}

	if (GetIniBool(section, L"rasterizer_state_merge", false, nullptr))
		shader->rs_override = 2;
}

struct PrimitiveTopology {
	const wchar_t *name;
	int val;
};

static const struct PrimitiveTopology PrimitiveTopologies[] = {
	{ L"UNDEFINED", 0},
	{ L"POINT_LIST", 1},
	{ L"LINE_LIST", 2},
	{ L"LINE_STRIP", 3},
	{ L"TRIANGLE_LIST", 4},
	{ L"TRIANGLE_STRIP", 5},
	{ L"LINE_LIST_ADJ", 10},
	{ L"LINE_STRIP_ADJ", 11},
	{ L"TRIANGLE_LIST_ADJ", 12},
	{ L"TRIANGLE_STRIP_ADJ", 13},
	{ L"1_CONTROL_POINT_PATCH_LIST", 33},
	{ L"2_CONTROL_POINT_PATCH_LIST", 34},
	{ L"3_CONTROL_POINT_PATCH_LIST", 35},
	{ L"4_CONTROL_POINT_PATCH_LIST", 36},
	{ L"5_CONTROL_POINT_PATCH_LIST", 37},
	{ L"6_CONTROL_POINT_PATCH_LIST", 38},
	{ L"7_CONTROL_POINT_PATCH_LIST", 39},
	{ L"8_CONTROL_POINT_PATCH_LIST", 40},
	{ L"9_CONTROL_POINT_PATCH_LIST", 41},
	{ L"10_CONTROL_POINT_PATCH_LIST", 42},
	{ L"11_CONTROL_POINT_PATCH_LIST", 43},
	{ L"12_CONTROL_POINT_PATCH_LIST", 44},
	{ L"13_CONTROL_POINT_PATCH_LIST", 45},
	{ L"14_CONTROL_POINT_PATCH_LIST", 46},
	{ L"15_CONTROL_POINT_PATCH_LIST", 47},
	{ L"16_CONTROL_POINT_PATCH_LIST", 48},
	{ L"17_CONTROL_POINT_PATCH_LIST", 49},
	{ L"18_CONTROL_POINT_PATCH_LIST", 50},
	{ L"19_CONTROL_POINT_PATCH_LIST", 51},
	{ L"20_CONTROL_POINT_PATCH_LIST", 52},
	{ L"21_CONTROL_POINT_PATCH_LIST", 53},
	{ L"22_CONTROL_POINT_PATCH_LIST", 54},
	{ L"23_CONTROL_POINT_PATCH_LIST", 55},
	{ L"24_CONTROL_POINT_PATCH_LIST", 56},
	{ L"25_CONTROL_POINT_PATCH_LIST", 57},
	{ L"26_CONTROL_POINT_PATCH_LIST", 58},
	{ L"27_CONTROL_POINT_PATCH_LIST", 59},
	{ L"28_CONTROL_POINT_PATCH_LIST", 60},
	{ L"29_CONTROL_POINT_PATCH_LIST", 61},
	{ L"30_CONTROL_POINT_PATCH_LIST", 62},
	{ L"31_CONTROL_POINT_PATCH_LIST", 63},
	{ L"32_CONTROL_POINT_PATCH_LIST", 64},
};

static void ParseTopology(CustomShader *shader, const wchar_t *section)
{
	const wchar_t *prefix = L"D3D11_PRIMITIVE_TOPOLOGY_";
	size_t prefix_len;
	wchar_t val[MAX_PATH];
	wchar_t *ptr;
	int i;

	shader->topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

	if (!GetIniStringAndLog(section, L"topology", 0, val, MAX_PATH))
		return;

	prefix_len = wcslen(prefix);
	ptr = val;
	if (!_wcsnicmp(ptr, prefix, prefix_len))
		ptr += prefix_len;


	for (i = 1; i < ARRAYSIZE(PrimitiveTopologies); i++) {
		if (!_wcsicmp(ptr, PrimitiveTopologies[i].name)) {
			shader->topology = (D3D11_PRIMITIVE_TOPOLOGY)PrimitiveTopologies[i].val;
			return;
		}

	}

	IniWarningW(L"Unrecognised primitive topology=%ls\n - [%ls]\n", val, section);
}

static void ParseSamplerState(CustomShader *shader, const wchar_t *section)
{
	D3D11_SAMPLER_DESC* desc = &shader->sampler_desc;
	wchar_t setting[MAX_PATH];

	memset(desc, 0, sizeof(D3D11_SAMPLER_DESC));

	//TODO: do not really understand the difference between normal and comparison filter 
	// and how they are depending on the comparison func. 
	// just used one ==> need further reconsideration
	desc->Filter = D3D11_FILTER_COMPARISON_ANISOTROPIC;
	desc->AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->MipLODBias = 0.0f;
	desc->MaxAnisotropy = 1;
	desc->ComparisonFunc = D3D11_COMPARISON_ALWAYS;
	desc->BorderColor[0] = 0;
	desc->BorderColor[1] = 0;
	desc->BorderColor[2] = 0;
	desc->BorderColor[3] = 0;
	desc->MinLOD = 0;
	desc->MaxLOD = 1;

	if (GetIniStringAndLog(section, L"sampler", 0, setting, MAX_PATH))
	{
		if (!_wcsicmp(setting, L"null"))
			return;

		if (!_wcsicmp(setting, L"point_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_MIN_LINEAR_MAG_MIP_POINT;
			shader->sampler_override = 1;
			return;
		}

		if (!_wcsicmp(setting, L"linear_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;
			shader->sampler_override = 1;
			return;
		}

		if (!_wcsicmp(setting, L"anisotropic_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_ANISOTROPIC;
			desc->MaxAnisotropy = 16; // TODO: is 16 necessary or maybe it should be provided by the config ini?
			shader->sampler_override = 1;
			return;
		}

		IniWarningW(L"Unknown sampler \"%ls\"\n - [%ls]\n", setting, section);
	}
}


// List of keys in [CustomShader] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *CustomShaderIniKeys[] = {
	L"vs", L"hs", L"ds", L"gs", L"ps", L"cs",
	L"max_executions_per_frame", L"flags",
	// OM Blend State overrides:
	L"blend", L"alpha", L"mask",
	L"blend[0]", L"blend[1]", L"blend[2]", L"blend[3]",
	L"blend[4]", L"blend[5]", L"blend[6]", L"blend[7]",
	L"alpha[0]", L"alpha[1]", L"alpha[2]", L"alpha[3]",
	L"alpha[4]", L"alpha[5]", L"alpha[6]", L"alpha[7]",
	L"mask[0]", L"mask[1]", L"mask[2]", L"mask[3]",
	L"mask[4]", L"mask[5]", L"mask[6]", L"mask[7]",
	L"alpha_to_coverage", L"sample_mask",
	L"blend_factor[0]", L"blend_factor[1]",
	L"blend_factor[2]", L"blend_factor[3]",
	L"blend_state_merge",
	// OM Depth Stencil State overrides:
	L"depth_enable", L"depth_write_mask", L"depth_func",
	L"stencil_enable", L"stencil_read_mask", L"stencil_write_mask",
	L"stencil_front", L"stencil_back", L"stencil_ref",
	L"depth_stencil_state_merge",
	// RS State overrides:
	L"fill", L"cull", L"front", L"depth_bias", L"depth_bias_clamp",
	L"slope_scaled_depth_bias", L"depth_clip_enable", L"scissor_enable",
	L"multisample_enable", L"antialiased_line_enable",
	L"rasterizer_state_merge",
	// IA State overrides:
	L"topology",
	// Sampler State overrides
	L"sampler", // TODO: add additional sampler parameter 
				// For now due to the lack of sampler as a custom resource only filtering is added no further parameter are implemented
	nullptr
};
static void _EnumerateCustomShaderSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring shader_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be
		// consistent in the unordered_map:
		shader_id = i->first;
		std::transform(shader_id.begin(), shader_id.end(), shader_id.begin(), ::towlower);

		// Construct a custom shader in the global list:
		customShaders[shader_id];
	}
}
static void EnumerateCustomShaderSections()
{
	IniSections::iterator lower, upper;

	customShaders.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCustomShader"));
	_EnumerateCustomShaderSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CustomShader"));
	_EnumerateCustomShaderSections(lower, upper);
}
static void ParseCustomShaderSections()
{
	CustomShaders::iterator i;
	const wstring *shader_id;
	CustomShader *custom_shader;
	wchar_t setting[MAX_PATH];
	bool failed;
	wstring namespace_path;

	for (i = customShaders.begin(); i != customShaders.end(); i++) {
		shader_id = &i->first;
		custom_shader = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", shader_id->c_str());

		failed = false;

		// Flags is currently just applied to every shader in the chain
		// because it's so rarely needed and it doesn't really matter.
		// We can add vs_flags and so on later if we really need to.
		if (GetIniStringAndLog(shader_id->c_str(), L"flags", 0, setting, MAX_PATH)) {
			custom_shader->compile_flags = parse_enum_option_string<const wchar_t *, D3DCompileFlags, wchar_t*>
				(D3DCompileFlagNames, setting, nullptr);
		}

		get_namespaced_section_path(i->first.c_str(), &namespace_path);

		if (GetIniString(shader_id->c_str(), L"vs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('v', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"hs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('h', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ds", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('d', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"gs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('g', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ps", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('p', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"cs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('c', setting, shader_id, &namespace_path);

		if (failed) {
			// Don't want to allow a shader to be run if it had an
			// error since we are likely to call Draw or Dispatch.
			// We used to erase this from the customShaders map, but
			// now that the command list in [Constants] is parsed
			// first there could still be a pointer to the erased
			// section. Just skip further processing so the command
			// list in this section is empty, and it will be
			// removed during the optimise_command_lists() call.
			IniWarningBeep();
			continue;
		}

		ParseBlendState(custom_shader, shader_id->c_str());
		ParseDepthStencilState(custom_shader, shader_id->c_str());
		ParseRSState(custom_shader, shader_id->c_str());
		ParseTopology(custom_shader, shader_id->c_str());
		ParseSamplerState(custom_shader, shader_id->c_str());

		custom_shader->max_executions_per_frame =
			GetIniInt(shader_id->c_str(), L"max_executions_per_frame", 0, nullptr);

		ParseCommandList(shader_id->c_str(), &custom_shader->command_list, &custom_shader->post_command_list, CustomShaderIniKeys);
	}
}

// "Explicit" means that this parses command lists sections that are
// *explicitly* called [CommandList*], as opposed to other sections that are
// implicitly command lists (such as ShaderOverride, Present, etc).
static void _EnumerateExplicitCommandListSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring section_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be
		// consistent in the unordered_map:
		section_id = i->first;
		std::transform(section_id.begin(), section_id.end(), section_id.begin(), ::towlower);

		// Construct an explicit command list section in the global list:
		explicitCommandListSections[section_id];
	}
}
static void EnumerateExplicitCommandListSections()
{
	IniSections::iterator lower, upper;

	explicitCommandListSections.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);
}

static void ParseExplicitCommandListSections()
{
	ExplicitCommandListSections::iterator i;
	ExplicitCommandListSection *command_list_section;
	const wstring *section_id;

	for (i = explicitCommandListSections.begin(); i != explicitCommandListSections.end(); i++) {
		section_id = &i->first;
		command_list_section = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", section_id->c_str());
		ParseCommandList(section_id->c_str(), &command_list_section->command_list, &command_list_section->post_command_list, nullptr);
	}
}

void FlagConfigReload(void *private_data)
{
	// When we reload the configuration, we are going to clear the existing
	// key bindings and reassign them. Naturally this is not a safe thing
	// to do from inside a key binding callback, so we just set a flag and
	// do this after the input subsystem has finished dispatching calls.
	G->config.gReloadConfigPending = true;

	// We defer wiping the user config (if requested) until the reload in
	// case something marks the user config as dirty between now and then:
	G->config.gWipeUserConfig = !!private_data;
}

bool RegisterIniKeyBinding(LPCWSTR app, LPCWSTR iniKey,
		InputCallback down_cb, InputCallback up_cb, int auto_repeat,
		void *private_data, InputDisableScope input_disable_scope)
{
	shared_ptr<InputCallbacks> callbacks = make_shared<InputCallbacks>(down_cb, up_cb, private_data);
	wchar_t keyName[MAX_PATH];

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return false;

	RegisterKeyBinding(iniKey, keyName, callbacks, auto_repeat, 0, 0, input_disable_scope);
	return true;
}

// Format a key binding from the ini file into a user friendly manner, intended
// for cases where we might want to show a key binding on the overlay.
// "no_modifiers VK_F10" -> "F10"
// "ctrl alt no_shift VK_F10" -> "Ctrl+Alt+F10"
wstring user_friendly_ini_key_binding(LPCWSTR app, LPCWSTR iniKey)
{
	wchar_t keyName[MAX_PATH];
	wstring ret;

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return L"<None>";

	std::wistringstream tokens(keyName);
	std::wstring token;

	while (std::getline(tokens, token, L' ')) {
		if (!_wcsnicmp(token.c_str(), L"no_", 3))
			continue;

		if (!_wcsnicmp(token.c_str(), L"VK_", 3))
			token.erase(0, 3);

		if (token.empty())
			continue;

		if (!ret.empty())
			ret += L'+';

		token[0] = towupper(token[0]);
		std::transform(token.begin() + 1, token.end(), token.begin() + 1, ::towlower);

		ret += token;
	}

	return ret;
}

void ToggleInput(void *private_data)
{
	input_settings.disable_input = !input_settings.disable_input;
	LogOverlayW(LOG_INFO, L"> %ls %ls key bindings\n", input_settings.disable_input ? L"Disabled" : L"Enabled", lookup_enum_name(InputDisableScopeNames, input_settings.disable_scope));
}

static void ToggleFullScreen(void *private_data)
{
	// SCREEN_FULLSCREEN has several options now, so to preserve the
	// current setting when toggled off we negate it:
	G->config.SCREEN_FULLSCREEN = -G->config.SCREEN_FULLSCREEN;
	LogInfo("> full screen forcing toggled to %d (will not take effect until next mode switch)\n", G->config.SCREEN_FULLSCREEN);
}

static void ForceFullScreen(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	IDXGISwapChain1 *swap_chain;

	if (!device)
		return;

	xxmi::d3d11::D3D11SwapChain *swapchain = device->GetSwapChain();

	LogInfo("> Switching to exclusive full screen mode\n");

	if (!swapchain) {
		LogOverlay(LOG_DIRE, "force_full_screen_on_key: Unable to find swap chain\n");
		return;
	}

	swap_chain = swapchain->GetOrigSwapChain1();

	swap_chain->SetFullscreenState(TRUE, nullptr);
	swap_chain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
}

static void warn_of_conflicting_d3dx(wchar_t *dll_ini_path)
{
	wchar_t exe_ini_path[MAX_PATH];
	DWORD attrib;

	if (!GetModuleFileName(nullptr, exe_ini_path, MAX_PATH))
		return;
	wcsrchr(exe_ini_path, L'\\')[1] = 0;
	wcscat(exe_ini_path, L"d3dx.ini");

	if (!wcscmp(dll_ini_path, exe_ini_path))
		return;

	attrib = GetFileAttributes(exe_ini_path);
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;

	LogOverlay(LOG_WARNING, "Detected a conflicting d3dx.ini in the game directory that is not being used.\n"
			"Using this configuration: %S\n", dll_ini_path);
}

// Caches TextureOverrides with match_index_count and match_vertex_count along with hash for fast lookup.
// Used in buffer region hashes tracking system.
void BuildTextureOverrideDrawMaps()
{
	G->shaders_d3d11.mTextureOverrideDrawIndexMap.clear();
	G->shaders_d3d11.mTextureOverrideDrawVertexMap.clear();

	for (auto& pair : G->shaders_d3d11.mTextureOverrideMap)
	{
		uint32_t hash = pair.first;
		TextureOverrideList& list = pair.second;

		for (TextureOverride& ov : list)
		{
			if (ov.match_index_count.op == FuzzyMatchOp::EQUAL && ov.match_index_count.rhs_type1 == FuzzyMatchOperandType::VALUE) {
				G->shaders_d3d11.mTextureOverrideDrawIndexMap[ov.match_index_count.val].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}
			if (ov.match_vertex_count.op == FuzzyMatchOp::EQUAL && ov.match_vertex_count.rhs_type1 == FuzzyMatchOperandType::VALUE) {
				G->shaders_d3d11.mTextureOverrideDrawVertexMap[ov.match_vertex_count.val].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}
		}
	}
}

// Loaders below are called from LoadConfigFile() exactly where their block
// sits in the original loading order; non-global statements (logging, INI
// parsing, key bindings, orchestration) stay in LoadConfigFile.

static void LoadLoggingGlobals()
{
	G->runtime.dump_all_profiles = GetIniBool(L"Logging", L"dump_all_profiles", false, nullptr);

	if (GetIniBool(L"Logging", L"debug_locks", false, nullptr))
		enable_lock_dependency_checks();

	G->config.gShowWarnings = GetIniBool(L"Logging", L"show_warnings", true, nullptr);
}

static void LoadSystemInitGlobals()
{
	// Allows to delay DLL initialization by given ms count
	G->config.gDllInitializationDelay = GetIniInt(L"System", L"dll_initialization_delay", 0, nullptr);

	// If enabled, prevents loading of includes during initialization
	G->config.gSkipEarlyIncludesLoad = GetIniBool(L"System", L"skip_early_includes_load", true, nullptr);

	// Allows to delay initial config reload (any negative number disables it)
	G->config.gConfigInitializationDelay = GetIniInt(L"System", L"config_initialization_delay", 0, nullptr);
	if (G->config.gConfigInitializationDelay < 0) {
		G->config.gConfigInitialized = true;
	}
}

// Read after the includes are parsed, so they can override these settings.
static void LoadSystemGlobals()
{
	// Allows to change interval between persistent vars autosaving to d3dx_user.ini (any negative number to disable it)
	G->config.gSettingsAutoSaveInterval = GetIniInt(L"System", L"settings_auto_save_interval", 60, nullptr);
	if (G->config.gSettingsAutoSaveInterval < 0) {
		G->config.gSettingsAutoSaveInterval = 2147483647;
	}

	// Controls whether saved values of persistent variables should be cleared when source mods are no longer detected (disabled or removed).
	G->config.clear_unknown_settings = GetIniBool(L"System", L"clear_unknown_settings", true, nullptr);

	// Allows to configure fallback screen resolution to be used as return for `window_width` and `window_height`
	G->config.gFallbackScreenWidth = GetIniInt(L"System", L"screen_width", 1920, nullptr);
	if (G->config.gFallbackScreenWidth < 640 || G->config.gFallbackScreenWidth > 15360) {
		G->config.gFallbackScreenWidth = 1920;
	}
	G->config.gFallbackScreenHeight = GetIniInt(L"System", L"screen_height", 1080, nullptr);
	if (G->config.gFallbackScreenHeight < 480 || G->config.gFallbackScreenHeight > 8640) {
		G->config.gFallbackScreenHeight = 1080;
	}

	G->runtime.gForceDetectColorSpace = GetIniBool(L"System", L"force_detect_color_space", false, nullptr);
}

static void LoadDeviceGlobals()
{
	wchar_t setting[MAX_PATH];

	G->config.SCREEN_WIDTH = GetIniInt(L"Device", L"width", -1, nullptr);
	G->config.SCREEN_HEIGHT = GetIniInt(L"Device", L"height", -1, nullptr);
	G->config.SCREEN_REFRESH = GetIniInt(L"Device", L"refresh_rate", -1, nullptr);

	if (GetIniStringAndLog(L"Device", L"filter_refresh_rate", 0, setting, MAX_PATH))
	{
		swscanf_s(setting, L"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
			G->config.FILTER_REFRESH + 0, G->config.FILTER_REFRESH + 1, G->config.FILTER_REFRESH + 2, G->config.FILTER_REFRESH + 3, 
			G->config.FILTER_REFRESH + 4, G->config.FILTER_REFRESH + 5, G->config.FILTER_REFRESH + 6, G->config.FILTER_REFRESH + 7, 
			G->config.FILTER_REFRESH + 8, G->config.FILTER_REFRESH + 9);
	}

	G->config.SCREEN_FULLSCREEN = GetIniInt(L"Device", L"full_screen", -1, nullptr);
	RegisterIniKeyBinding(L"Device", L"toggle_full_screen", ToggleFullScreen, nullptr, 0, nullptr);
	RegisterIniKeyBinding(L"Device", L"force_full_screen_on_key", ForceFullScreen, nullptr, 0, nullptr);
	G->config.SCREEN_ALLOW_COMMANDS = GetIniBool(L"Device", L"allow_windowcommands", false, nullptr);
	G->runtime.mResolutionInfo.from = GetIniEnumClass(L"Device", L"get_resolution_from", GetResolutionFrom::INVALID, nullptr, GetResolutionFromNames);
}

// What the user wrote in cache_resource_data, kept apart from the types region hashing adds on top.
static DataCacheBindFlags user_cache_resource_data = DataCacheBindFlags::INVALID;

// Cross-cluster loader: the one place a loader interleaves shaders, resources
// and runtime writes. Source order is preserved on purpose, so the writes keep
// their original positions among each other rather than grouping per cluster.
static void LoadRenderingGlobals()
{
	wchar_t setting[MAX_PATH];

	G->resources.shader_hash_type = GetIniEnumClass(L"Rendering", L"shader_hash", ShaderHashType::FNV, nullptr, ShaderHashNames);
	G->resources.texture_hash_version = GetIniInt(L"Rendering", L"texture_hash", 0, nullptr);

	G->resources.dhash_mip_size = GetIniInt(L"Rendering", L"dhash_mip_size", 256, nullptr);
	G->resources.dhash_allow_rehash = GetIniBool(L"Rendering", L"dhash_allow_rehash", false, nullptr);

	if (GetIniStringAndLog(L"Rendering", L"override_directory", 0, G->shaders.SHADER_PATH, MAX_PATH))
	{
		while (G->shaders.SHADER_PATH[wcslen(G->shaders.SHADER_PATH) - 1] == L' ')
			G->shaders.SHADER_PATH[wcslen(G->shaders.SHADER_PATH) - 1] = 0;
		if (G->shaders.SHADER_PATH[1] != ':' && G->shaders.SHADER_PATH[0] != '\\')
		{
			GetModuleFileName(migoto_handle, setting, MAX_PATH);
			wcsrchr(setting, L'\\')[1] = 0;
			wcscat(setting, G->shaders.SHADER_PATH);
			wcscpy(G->shaders.SHADER_PATH, setting);
		}
		// Create directory?
		CreateDirectoryEnsuringAccess(G->shaders.SHADER_PATH);
		ScopedPhaseTimer index_timer("ShaderFixes index");
		RebuildShaderFixesIndex();
	}
	if (GetIniStringAndLog(L"Rendering", L"cache_directory", 0, G->shaders.SHADER_CACHE_PATH, MAX_PATH))
	{
		while (G->shaders.SHADER_CACHE_PATH[wcslen(G->shaders.SHADER_CACHE_PATH) - 1] == L' ')
			G->shaders.SHADER_CACHE_PATH[wcslen(G->shaders.SHADER_CACHE_PATH) - 1] = 0;
		if (G->shaders.SHADER_CACHE_PATH[1] != ':' && G->shaders.SHADER_CACHE_PATH[0] != '\\')
		{
			GetModuleFileName(migoto_handle, setting, MAX_PATH);
			wcsrchr(setting, L'\\')[1] = 0;
			wcscat(setting, G->shaders.SHADER_CACHE_PATH);
			wcscpy(G->shaders.SHADER_CACHE_PATH, setting);
		}
		// Create directory?
		CreateDirectoryEnsuringAccess(G->shaders.SHADER_CACHE_PATH);
	}

	G->shaders.CACHE_SHADERS = GetIniBool(L"Rendering", L"cache_shaders", false, nullptr);
	G->shaders.DISABLE_REGEX_CACHE = GetIniBool(L"Rendering", L"disable_shader_regex_cache", false, nullptr);
	G->shaders.async_shader_regex = GetIniBool(L"Rendering", L"async_shader_regex", false, nullptr);
	G->resources.async_resource_load = GetIniBool(L"Rendering", L"async_resource_load", false, nullptr);

	// An unparsable value is warned about by the getter and reads as the default.
	int async_frame_budget = GetIniInt(L"Rendering", L"async_frame_budget", 0, nullptr);
	if (async_frame_budget < 0) {
		IniWarning("async_frame_budget: %d is negative, using 0 (unlimited)\n", async_frame_budget);
		async_frame_budget = 0;
	}
	G->async_apply_budget.set_limit((unsigned)async_frame_budget);

	// Read-ahead target for the packed cache blob, in bytes. 0 disables it.
	// Clamped here as well as at the read site so a bad value is rejected once, rather than silently on every read.
	int read_ahead = GetIniInt(L"Rendering", L"shader_cache_read_ahead", (int)BlobStore::read_ahead_default(), nullptr);
	if (read_ahead < 0) {
		LogWarning("shader_cache_read_ahead: %d is negative, using 0 (read-ahead off)\n", read_ahead);
		read_ahead = 0;
	}
	uint64_t clamped = BlobStore::clamp_read_ahead((uint64_t)read_ahead);
	if (clamped != (uint64_t)read_ahead)
		LogWarning("shader_cache_read_ahead: %d exceeds the %Iu byte maximum, clamping\n",
				read_ahead, BlobStore::read_ahead_max());
	G->shaders.SHADER_CACHE_READ_AHEAD = clamped;
	G->runtime.SCISSOR_DISABLE = GetIniBool(L"Rendering", L"rasterizer_disable_scissor", false, nullptr);
	G->resources.track_texture_updates = GetIniBoolOrInt(L"Rendering", L"track_texture_updates", 0, nullptr);

	if (GetIniStringAndLog(L"Rendering", L"cache_resource_data", 0, setting, MAX_PATH)) {
		if (wcscmp(setting, L"none") == 0)
			user_cache_resource_data = DataCacheBindFlags::INVALID;
		else
			user_cache_resource_data = parse_enum_option_string<const wchar_t*, DataCacheBindFlags, wchar_t*>
				(DataCacheBindFlagNames, setting, nullptr);
	}

	G->resources.track_region_hashes = GetIniBool(L"Rendering", L"track_region_hashes", false, nullptr);
	// The buffer types region hashing needs in RAM are only known once every command list is parsed.
	ClearRegionHashTypes();

	G->resources.track_implicit_index_buffers = GetIniBool(L"Rendering", L"track_implicit_index_buffers", false, nullptr);
	G->resources.allow_buffer_resize = GetIniBool(L"Rendering", L"allow_buffer_resize", true, nullptr);
	G->shaders.assemble_signature_comments = GetIniBool(L"Rendering", L"assemble_signature_comments", false, nullptr);
	G->shaders.disassemble_undecipherable_custom_data = GetIniBool(L"Rendering", L"disassemble_undecipherable_custom_data", false, nullptr);
	G->shaders.patch_cb_offsets = GetIniBool(L"Rendering", L"patch_assembly_cb_offsets", false, nullptr);
	G->shaders.recursive_include = GetIniBoolOrInt(L"Rendering", L"recursive_include", false, nullptr);
}

static void LoadExportGlobals()
{
	G->shaders.EXPORT_FIXED = GetIniBool(L"Rendering", L"export_fixed", false, nullptr);
	G->shaders.EXPORT_SHADERS = GetIniBool(L"Rendering", L"export_shaders", false, nullptr);
	G->shaders.EXPORT_HLSL = GetIniInt(L"Rendering", L"export_hlsl", 0, nullptr);
	G->shaders.EXPORT_BINARY = GetIniBool(L"Rendering", L"export_binary", false, nullptr);
	G->shaders.DumpUsage = GetIniBool(L"Rendering", L"dump_usage", false, nullptr);
}

// Cross-cluster pair: the clamp of config.IniParamsReg must run before the
// decompiler copy reads it, so both writes stay together in source order.
static void LoadIniParamGlobals()
{
	G->config.IniParamsReg = GetIniInt(L"Rendering", L"ini_params", 120, nullptr);
	G->runtime_d3d11.decompiler_settings.IniParamsReg = G->config.IniParamsReg;
	if (G->config.IniParamsReg >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) {
		IniWarningW(L"Option ini_params=%i out of range\n - [%ls]\n", G->config.IniParamsReg, INI_FILENAME);
		G->config.IniParamsReg = -1;
	}
}

// Automatic section
static void LoadDecompilerGlobals()
{
	wchar_t setting[MAX_PATH];

	G->runtime_d3d11.decompiler_settings.fixSvPosition = GetIniBool(L"Rendering", L"fix_sv_position", false, nullptr);
	G->runtime_d3d11.decompiler_settings.recompileVs = GetIniBool(L"Rendering", L"recompile_all_vs", false, nullptr);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTexture1", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *end = RightStripA(buf);
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTextureReg1 = *end; *(end - 1) = 0;
		char *start = buf; while (isspace(*start)) start++;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTexture1 = start;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTexture2", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *end = RightStripA(buf);
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTextureReg2 = *end; *(end - 1) = 0;
		char *start = buf; while (isspace(*start)) start++;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTexture2 = start;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionTexture", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_PositionTexture = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionCalc", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_WorldPosCalc = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_Dependencies1", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.ZRepair_Dependencies1.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_Dependencies2", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.ZRepair_Dependencies2.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_InvTransform", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.InvTransforms.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTextureHash", 0, setting, MAX_PATH))
	{
		uint32_t hash;
		swscanf_s(setting, L"%08lx", &hash);
		G->resources.ZBufferHashToInject = hash;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthBuffer = !!G->resources.ZBufferHashToInject;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_BackProjectionTransform1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.BackProject_Vector1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_BackProjectionTransform2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.BackProject_Vector2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_ID1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_ID2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition1Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_MUL1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition2Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_MUL2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_MatrixOperand1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.MatrixPos_ID1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_MatrixOperand1Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.MatrixPos_MUL1 = readStringParameter(setting);
}

static void LoadCommandListGlobals()
{
	G->runtime_d3d11.constants_command_list.clear();
	G->runtime_d3d11.post_constants_command_list.clear();
}

static void LoadPresentCommandListGlobals()
{
	G->runtime_d3d11.present_command_list.clear();
	G->runtime_d3d11.post_present_command_list.clear();
}

static void LoadClearRtvCommandListGlobals()
{
	G->runtime_d3d11.clear_rtv_command_list.clear();
	G->runtime_d3d11.post_clear_rtv_command_list.clear();
}

static void LoadClearDsvCommandListGlobals()
{
	G->runtime_d3d11.clear_dsv_command_list.clear();
	G->runtime_d3d11.post_clear_dsv_command_list.clear();
}

static void LoadClearUavUintCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_uint_command_list.clear();
	G->runtime_d3d11.post_clear_uav_uint_command_list.clear();
}

static void LoadClearUavFloatCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_float_command_list.clear();
	G->runtime_d3d11.post_clear_uav_float_command_list.clear();
}

// Caching a buffer type diverts every Map of it, so region hashing only caches what the loaded INIs hash.
static void apply_cache_resource_data()
{
	// A reload already holds the critical section, which is recursive;
	// the startup load does not.
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const DataCacheBindFlags before = G->resources.cache_resource_data;

	G->resources.cache_resource_data = xxmi::EffectiveCacheTypes(user_cache_resource_data,
			G->resources.track_region_hashes, RegionHashTypes());

	if (!xxmi::CacheTypesWidened(before, G->resources.cache_resource_data))
		return;

	ClearAllResourceDataCaches();
}

// The overlay is the only channel that works without a log file;
// the debugger line covers a game that is run without one shown.
static void WarnLogOpenFailed(const wchar_t *logFilename, int err)
{
	IniWarningW(L"Cannot open log file, logging disabled\n - %ls (errno %d)\n", logFilename, err);

	wchar_t debug_line[MAX_PATH + 64];
	swprintf_s(debug_line, ARRAYSIZE(debug_line), L"3DMigoto: cannot open log file %ls (errno %d)\n", logFilename, err);
	OutputDebugStringW(debug_line);
}

// The ini sections are not parsed yet, so the value goes through the shared bool parser from a one-key stand-in.
// An empty or missing value is left out: both resolve to the default.
static bool ReadEarlyIniBool(const wchar_t *section, const wchar_t *key, bool def, const wchar_t *iniFile)
{
	wchar_t value[MAX_PATH] = { 0 };
	GetPrivateProfileString(section, key, L"", value, MAX_PATH, iniFile);

	if (value[0] == L'\0')
		return def;

	RegisterIniHostPolicy();

	IniSections early_sections;
	early_sections[section].kv_map[key] = value;

	return xxmi::host::GetIniBool(early_sections, section, key, def, nullptr, false);
}

// The only place that raises gLogVerbosity: an enabled level is never visible while LogFile is null.
// The header, banner and buffering belong to opening the file, so a later level change leaves them alone.
static void ApplyLogVerbosity(LogVerbosity level, const wchar_t *logFilename, bool unbuffered)
{
	if (level == LogVerbosity::INVALID)
		level = LogVerbosity::DISABLED;

	bool opened = false;
	int unbuffered_result = 0;
	if (level != LogVerbosity::DISABLED && !LogFile)
	{
		LogFile = _wfsopen(logFilename, L"w", _SH_DENYNO);
		if (!LogFile)
		{
			WarnLogOpenFailed(logFilename, errno);
			level = LogVerbosity::DISABLED;
		}
		else
		{
			opened = true;

			// setvbuf is only defined before the first write to the stream.
			if (unbuffered)
				unbuffered_result = setvbuf(LogFile, nullptr, _IONBF, 0);
		}
	}

	// Published only after the open and setvbuf, so a thread that sees the level also sees a usable stream.
	gLogVerbosity = level;

	if (opened)
	{
		LogWarning("\nD3D11 DLL starting init - v %s - %s\n", VER_FILE_VERSION_STR, LogTime().c_str());

		wchar_t our_path[MAX_PATH], exe_path[MAX_PATH];
		GetModuleFileName(migoto_handle, our_path, MAX_PATH);
		GetModuleFileName(nullptr, exe_path, MAX_PATH);

		LogWarning("Game path: %S\n", exe_path);
		LogWarning("3DMigoto path: %S\n\n", our_path);

		LogInfoW(L"----------- " INI_FILENAME L" settings -----------\n");

		LogInfo("[Logging]\n");
		LogInfoW(L"  log_level=%ls\n", lookup_enum_name(LogVerbosityNames, gLogVerbosity));

		// Unbuffered logging removes the need for fflush calls and makes active files easy to open.
		if (unbuffered)
		{
			LogInfo("    unbuffered return: %d\n", unbuffered_result);
		}
	}

	gLogDebug = gLogVerbosity == LogVerbosity::DEBUG;
}

// The early read only sees d3dx.ini, so an included ini's override is applied here.
static void ApplyIncludedLogLevel(const wchar_t *logFilename)
{
	bool found = false;
	const LogVerbosity level = GetIniEnumClass(L"Logging", L"log_level", LogVerbosity::INVALID, &found, LogVerbosityNames);

	if (found && level != gLogVerbosity)
		ApplyLogVerbosity(level, logFilename, GetIniBool(L"Logging", L"unbuffered", false, nullptr));
}

void LoadConfigFile()
{
	wchar_t iniFile[MAX_PATH], logFilename[MAX_PATH];
	wchar_t setting[MAX_PATH];

	reload_sub_timers = ReloadSubPhaseTimers();

	setlocale(LC_CTYPE, "en_US.UTF-8");

	if (!GetModuleFileName(migoto_handle, iniFile, MAX_PATH))
		DoubleBeepExit();
	wcsrchr(iniFile, L'\\')[1] = 0;
	wcscpy(logFilename, iniFile);
	wcscat(iniFile, INI_FILENAME);
	wcscat(logFilename, L"d3d11_log.txt");
	warn_of_conflicting_d3dx(iniFile);

	// Log all settings that are _enabled_, in order, 
	// so that there is no question what settings we are using.

	// [Logging]

	LogVerbosity early_level = LogVerbosity::INVALID;

	// GetPrivateProfileString is used because we need to initialize LogFile before using GetIni* helpers.
	static wchar_t log_level[MAX_PATH] = { 0 };
	GetPrivateProfileString(L"Logging", L"log_level", L"", log_level, MAX_PATH, iniFile);
	const bool log_level_specified = log_level[0] != L'\0';

	if (log_level_specified)
	{
		// New: `log_level` takes precedence over legacy options.
		early_level = lookup_enum_val(LogVerbosityNames, static_cast<const wchar_t*>(log_level), LogVerbosity::INVALID);
	}

	if (early_level == LogVerbosity::INVALID)
	{
		// Handle legacy `calls` option.
		const bool log_calls = GetPrivateProfileInt(L"Logging", L"calls", 0, iniFile);
		if (log_calls)
		{
			early_level = LogVerbosity::INFO;  // `calls` option historically toggles logging.
		}

		// Handle legacy `debug` option.
		const bool log_debug = GetPrivateProfileInt(L"Logging", L"debug", 0, iniFile);
		if (log_debug && log_calls)  // `debug` option historically relies on `calls = 1` set.
		{
			early_level = LogVerbosity::DEBUG;
		}
	}

	// Only d3dx.ini is readable before the ini is parsed.
	// gLogVerbosity still has its old value here, which is only enabled while the file is open,
	// so the log policy behind the bool read cannot write to a null file.
	ApplyLogVerbosity(early_level, logFilename, ReadEarlyIniBool(L"Logging", L"unbuffered", false, iniFile));

	// emplace() destroys the previous timer first, so phases log back to back.
	std::optional<ScopedPhaseTimer> phase;

	phase.emplace("ini file read (d3dx.ini)");
	ParseIniFile(iniFile);
	phase.reset();

	InsertBuiltInIniSections();

	// Set the CPU affinity based upon d3dx.ini setting.  Useful for debugging and shader hunting in AC3.
	if (GetIniBool(L"Logging", L"force_cpu_affinity", false, nullptr))
	{
		const DWORD one = 0x01;
		const BOOL affinity = SetProcessAffinityMask(GetCurrentProcess(), one);
		LogInfo("    force_cpu_affinity return: %s\n", affinity ? "true" : "false");
	}

	// If specified in Logging section, wait for Attach to Debugger.
	int debugger = GetIniInt(L"Logging", L"waitfordebugger", 0, nullptr);
	if (debugger > 0)
	{
		do
		{
			Sleep(250);
		} while (!IsDebuggerPresent());
		if (debugger > 1)
			__debugbreak();
	}

	debugger = GetIniInt(L"Logging", L"crash", false, nullptr);
	if (debugger)
		install_crash_handler(debugger);

	LoadLoggingGlobals();

	// [Include]
	LogInfo("[Include]\n");

	LoadSystemInitGlobals();

	if (G->config.gConfigInitialized || !G->config.gSkipEarlyIncludesLoad) {
		phase.emplace("ini file read (includes and user config)");
		ParseIncludedIniFiles();
		// User config is loaded very last to allow it to override all other ini files.
		ParsePersistentSettings();
		phase.reset();

		ApplyIncludedLogLevel(logFilename);
	}

	phase.emplace("globals and Constants");

	// [System]
	LogInfo("[System]\n");

	// TODO: Enable this by default if wider testing goes well:
	input_settings.check_foreground_window = GetIniBool(L"System", L"check_foreground_window", false, nullptr);

	LoadSystemGlobals();

	// [Input]
	LogInfo("[Input]\n");
	RegisterIniKeyBinding(L"Input", L"toggle_input", ToggleInput, nullptr, 0, nullptr);
	const bool disable_input_initialized = input_settings.disable_scope != InputDisableScope::INVALID;
	input_settings.disable_scope = GetIniEnumClass(L"Input", L"input_disable_mode", InputDisableScope::MODS, nullptr, InputDisableScopeNames);
	if (!disable_input_initialized)
		input_settings.disable_input = !GetIniBool(L"Input", L"input", true, nullptr);

	// [Device] (DXGI parameters)
	LogInfo("[Device]\n");
	LoadDeviceGlobals();

	hide_hardware_cursor = GetIniBool(L"Device", L"hide_cursor", false, nullptr);

	// [Rendering]
	LogInfo("[Rendering]\n");

	LoadRenderingGlobals();

	LoadExportGlobals();

	LoadIniParamGlobals();

	// Automatic section
	LoadDecompilerGlobals();

	if (GetIniString(L"System", L"additional_foreground_window", nullptr, setting, MAX_PATH))
		input_settings.additional_foreground_window_title = setting;

	// [Hunting]
	ParseHuntingSection();

	// Must be done prior to parsing any command list sections, as every
	// section registered in this set will be a candidate for optimisation:
	registered_command_lists.clear();
	G->config.implicit_post_checktextureoverride_used = false;

	// Splitting the enumeration of these sections out from parsing them as
	// they can be referenced from other command list sections, keys and
	// presets (via the run command), including sections of the same type.
	// Most of the other sections don't need this so long as we parse them
	// in an appropriate order so that sections that can be referred to are
	// parsed before sections that can refer to them (e.g. Resource
	// sections are parsed before all command list sections for this
	// reason), but these are special since they can both refer to other
	// sections and be referred to by other sections, and we don't want the
	// parse order to determine if the reference will work or not.
	EnumerateCustomShaderSections();
	EnumerateExplicitCommandListSections();
	// Splitting enumeration of presets out, because [Constants] could
	// theoretically use a preset (however unlikely), but needs to be
	// parsed before presets to allocate any global variables that
	// [Preset]s may refer to:
	EnumeratePresetOverrideSections();

	// This is the only command list we permit to allocate global variables,
	// so we parse it before all other command lists, key bindings and
	// presets that may use those variables.
	ParseConstantsSection();
	phase.reset();

	// Must be done before any command lists that may refer to them:
	ParseFilterSections();

	phase.emplace("Resource sections");
	ParseResourceSections();
	phase.reset();

	ParseSoundSections();

	phase.emplace("command list sections");

	// Second pass for the Constants command list:
	LoadCommandListGlobals();
	ParseCommandList(L"Constants", &G->runtime_d3d11.constants_command_list, &G->runtime_d3d11.post_constants_command_list, nullptr);

	// Must be done after [Constants] has allocated global variables:
	RegisterPresetKeyBindings();
	ParsePresetOverrideSections();

	// Used to have to do CustomShaders before other command lists in case
	// any failed and had their sections erased, but no longer matters.
	ParseCustomShaderSections();
	ParseExplicitCommandListSections();

	phase.emplace("ShaderOverride");
	ParseShaderOverrideSections();

	phase.emplace("ShaderRegex");
	ParseShaderRegexSections();

	phase.emplace("TextureOverride");
	ParseTextureOverrideSections();
	phase.reset();

	// Build match_index_cound and match_vertex_count based cache for TextureOverride's
	if (G->resources.track_region_hashes)
		BuildTextureOverrideDrawMaps();

	phase.emplace("present and clear command lists");
	LogInfo("[Present]\n");
	LoadPresentCommandListGlobals();
	ParseCommandList(L"Present", &G->runtime_d3d11.present_command_list, &G->runtime_d3d11.post_present_command_list, nullptr);

	LogInfo("[ClearRenderTargetView]\n");
	LoadClearRtvCommandListGlobals();
	ParseCommandList(L"ClearRenderTargetView", &G->runtime_d3d11.clear_rtv_command_list, &G->runtime_d3d11.post_clear_rtv_command_list, nullptr);

	LogInfo("[ClearDepthStencilView]\n");
	LoadClearDsvCommandListGlobals();
	ParseCommandList(L"ClearDepthStencilView", &G->runtime_d3d11.clear_dsv_command_list, &G->runtime_d3d11.post_clear_dsv_command_list, nullptr);

	LogInfo("[ClearUnorderedAccessViewUint]\n");
	LoadClearUavUintCommandListGlobals();
	ParseCommandList(L"ClearUnorderedAccessViewUint", &G->runtime_d3d11.clear_uav_uint_command_list, &G->runtime_d3d11.post_clear_uav_uint_command_list, nullptr);

	LogInfo("[ClearUnorderedAccessViewFloat]\n");
	LoadClearUavFloatCommandListGlobals();
	ParseCommandList(L"ClearUnorderedAccessViewFloat", &G->runtime_d3d11.clear_uav_float_command_list, &G->runtime_d3d11.post_clear_uav_float_command_list, nullptr);
	phase.reset();

	// Every command list is parsed now, so bind flags can be resolved
	// through chains of custom resource references:
	PropagateDeferredBindFlags();
	apply_cache_resource_data();

	reload_sub_timers.Log();

	LogInfo("\n");

	if (hide_hardware_cursor)
		InstallMouseHooks(hide_hardware_cursor);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	emit_ini_warning_tone();
}

static void ResetUnknownSettingsCache()
{
	unknown_variables.clear();
	G->config.last_unknown_settings_hash = G->config.current_unknown_settings_hash;
	G->config.current_unknown_settings_hash = 0;
}

void RegisterUnknownSetting(const wchar_t* name, const float value)
{
	unknown_variables[name] = value;
}

uint32_t HashUnknownSettings()
{
	uint32_t hash = 0;

	for (const auto& entry : unknown_variables)
	{
		hash = crc32c_hw(hash, entry.first.data(), entry.first.size() * sizeof(wchar_t));
		hash = crc32c_hw(hash, &entry.second, sizeof(entry.second));
	}

	return hash;
}

// Report unknown persistent variables found during the most recent config load.
static void ShowUnknownSettingsNotification()
{
	if (unknown_variables.empty())
		return;

	const auto it = unknown_variables.begin();

	const wchar_t* cleanup_message = G->config.clear_unknown_settings
		? L" Unknown settings clean-up will remove them from d3dx_user.ini on next config reload\n"
		L" To disable unknown settings clean-up, set \"clear_unknown_settings = 0\" inside d3dx.ini and restart the game\n"
		: L" Unknown settings clean-up is disabled, so they will stay in d3dx_user.ini\n"
		L" To enable unknown settings clean-up, set \"clear_unknown_settings = 1\" inside d3dx.ini and restart the game\n";

	LogOverlayW(LOG_WARNING,
		L"NOTICE: Detected %d unknown user settings in d3dx_user.ini\n"
		L" This is normal if you removed/changed any mods\n"
		L"%ls"
		L" Press %ls to reload the config now, or %ls to reset all settings to default\n"
		L" The first unrecognised entry was: \"%ls = %f\"\n",
		unknown_variables.size(),
		cleanup_message,
		user_friendly_ini_key_binding(L"Hunting", L"reload_config").c_str(),
		user_friendly_ini_key_binding(L"Hunting", L"wipe_user_config").c_str(),
		it->first.c_str(),
		it->second);

	for (auto& entry : unknown_variables)
		LogWarningW(L"Unrecognised persistent variable: %ls = %f\n", entry.first.c_str(), entry.second);
}

// Save the currently known persistent variables to d3dx_user.ini.
// Unknown variables are handled separately by HandleUnknownPersistentSettings():
// they are discovered by LoadConfigFile() after this function runs and may be
// appended back to the file separately.
bool SavePersistentSettings(bool force)
{
	G->config.gSettingsSaveTime = G->timing.gTime;

	if (!G->config.user_config_dirty && !force)
		return false;

	setlocale(LC_CTYPE, "en_US.UTF-8");

	// TODO: Ability to update existing file rather than overwriting:
	//wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"r+");
	//if (!f)

	FILE* f;
	wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"w");
	if (!f)
	{
		LogWarning("Unable to save settings in %S\n", G->config.user_config.c_str());
		setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());
		return false;
	}

	LogInfo("Saving user settings to %S\n", G->config.user_config.c_str());

	fputs("; AUTOMATICALLY GENERATED FILE - DO NOT EDIT\n"
	      ";\n"
	      "; 3DMigoto will overwrite this file whenever any persistent settings are\n"
	      "; altered by hot key or command list. Tag global variables with the \"persist\"\n"
	      "; keyword to save them in this file. Use the post keyword in the [Constants]\n"
	      "; command list if you need to do any intialisation after this file is loaded.\n"
	      ";\n"
	      "[Constants]\n", f);

	for (auto global : persistent_variables)
		fprintf_s(f, "%ls = %.9g\n", global->name.c_str(), global->fval);

	G->config.user_config_dirty = false;

	fclose(f);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	return true;
}

// Append unknown persistent variables to the user config. This is safe because
// SavePersistentSettings() rewrites the file before every config reload, so
// anything appended here is temporary: it will disappear on the next reload
// unless HandleUnknownPersistentSettings() appends it again.
bool SaveUnknownPersistentSettings()
{
	if (unknown_variables.empty())
		return false;

	setlocale(LC_CTYPE, "en_US.UTF-8");

	FILE* f;
	wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"a");
	if (!f)
	{
		LogWarning("Unable to save unknown settings in %S\n", G->config.user_config.c_str());
		setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());
		return false;
	}

	LogInfo("Saving unknown user settings to %S\n", G->config.user_config.c_str());

	for (auto& entry : unknown_variables)
		fprintf_s(f, "%ls = %.9g\n", entry.first.c_str(), entry.second);

	fclose(f);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	return true;
}

// Handle unknown persistent variables discovered by LoadConfigFile().
//
// If clear_unknown_settings is disabled, unknown variables are always appended
// to d3dx_user.ini so they are permanently preserved across config reloads.
//
// If clear_unknown_settings is enabled, unknown variables are given one reload
// grace period: they are appended to d3dx_user.ini when first encountered, so
// they can become recognised after the next reload. If they are still unknown
// on that next reload, they are considered stale and are removed instead.
static void HandleUnknownPersistentSettings()
{
	if (unknown_variables.empty())
		return;

	if (!G->config.clear_unknown_settings)
	{
		// Cleanup is disabled: keep unknown settings permanently.

		// Write d3dx_user.ini only if unknown settings changed since last config reload.
		if (G->config.current_unknown_settings_hash != G->config.last_unknown_settings_hash)
		{
			// Write current persistent variables to d3dx_user.ini (purge all unknowns).
			SavePersistentSettings(true);
			// Write unknowns to d3dx_user.ini.
			SaveUnknownPersistentSettings();
		}
		ShowUnknownSettingsNotification();
		return;
	}

	// If the unknown settings have remained unchanged across a reload,
	// consider them stale and remove them.
	if (G->config.current_unknown_settings_hash == G->config.last_unknown_settings_hash)
	{
		LogOverlayW(LOG_WARNING, L"> Cleared %d unknown user settings from d3dx_user.ini\n", unknown_variables.size());
		unknown_variables.clear();
		// Write current persistent variables to d3dx_user.ini (purge all unknowns).
		SavePersistentSettings(true);
	}
	else
	{
		// First time we've seen these unknown settings: do nothing.
		// Before config reload we've already saved them to d3dx_user.ini.
		// This way they get a chance to become recognised again.
	}

	ShowUnknownSettingsNotification();
}

// Delete the entire persistent user config, including any unknown variables
// retained from previous config loads.
static void WipeUserConfig()
{
	G->config.gWipeUserConfig = false;
	G->config.user_config_dirty = false;

	unknown_variables.clear();
	G->config.current_unknown_settings_hash = 0;
	G->config.last_unknown_settings_hash = 0;

	DeleteFile(G->config.user_config.c_str());

	LogOverlayW(LOG_INFO, L"> Wiped user config file d3dx_user.ini\n");
}

static void MarkAllShadersDeferredUnprocessed()
{
	ShaderReloadMap::iterator i;

	for (i = G->shaders_d3d11.mReloadedShaders.begin(); i != G->shaders_d3d11.mReloadedShaders.end(); i++) {
		// Whenever we reload the config we clear the processed flag on
		// all auto patched shaders to ensure that they will be
		// re-patched using the current patterns in the d3dx.ini. This
		// is separate from the deferred_replacement_candidate flag,
		// which will be set in the shader reload routine for any
		// shaders that have been removed from disk, and removed from
		// any that are loaded from disk:
		i->second.deferred_replacement_processed = false;

		// A job still running was started under the old patterns:
		// let go of it so it completes into nobody and the shader is analysed again.
		i->second.regex_job.reset();
	}

	// TODO: If ShaderRegex hash is unchanged leave these shaders in place
	// and just update the ShaderOverrides & filter_index
}

void ReloadConfig(xxmi::d3d11::D3D11Device *device)
{
	ScopedPhaseTimer total_timer("total");
	std::optional<ScopedPhaseTimer> phase;

	auto start = std::chrono::high_resolution_clock::now();

	StartLogWriteTiming();

	xxmi::d3d11::D3D11Context *context = device->GetD3D11Context();

	{
		// Serialize config reload against other threads that may access the global
		// configuration state. ReloadConfig() replaces/clears many global structures,
		// so they must not be observed in a partially reloaded state.
		phase.emplace("lock wait");
		CriticalSectionGuard(&G->locks.mCriticalSection);

		phase.emplace("free and clear");

		// Clears any notices currently displayed on the overlay. This ensures
		// that any notices that haven't timed out yet (e.g. from a previous
		// failed reload attempt) are removed so that the only messages
		// displayed will be relevant to the current reload attempt.
		//
		// The shader reload is separate and will also attempt to clear old
		// notices - ClearNotices() itself will ensure that only the first one
		// of these actually takes effect in the current frame.
		ClearNotices();

		// Clear the key bindings. There may be other things that need to be
		// cleared as well, but for the sake of clarity I'd rather clear as
		// many as possible inside LoadConfigFile() where they are set.
		ClearKeyBindings();

		LogWarningW(
			L"\n\n"
			L"------------------------------------------------------------------------------------------------------\n"
			L" Reloading " INI_FILENAME L"...\n"
			L"------------------------------------------------------------------------------------------------------\n"
		);

		if (G->config.gWipeUserConfig)
			WipeUserConfig();

		G->config.gReloadConfigPending = false;
		G->config.iniParamsReserved = 0;

		// Clear active command lists set, as the pointers in this set will
		// become invalid as the config is reloaded:
		clear_command_list_profiling();

		// Reset the counters on the global parameter save area:
		OverrideSave.Reset();

		// Save both currently known and unknown persistent variables to d3dx_user.ini.
		// Result is loaded back by LoadConfigFile() as final step of includes parsing.
		if (SavePersistentSettings())
			SaveUnknownPersistentSettings();

		// Reset unknown variables map, so LoadConfigFile() could detect them from scratch.
		ResetUnknownSettingsCache();
		phase.reset();

		// Parse d3dx.ini and all includes.
		LoadConfigFile();

		G->config.current_unknown_settings_hash = HashUnknownSettings();

		setlocale(LC_CTYPE, "en_US.UTF-8");

		optimise_command_lists(device);

		phase.emplace("MarkAll");
		MarkAllShadersDeferredUnprocessed();
		phase.reset();
	}

	phase.emplace("[Constants] run");

	// Execute the [Constants] command list in the immediate context to
	// initialise iniParams and perform any other custom initialisation the
	// user may have defined:
	if (context) {
		if (G->config_d3d11.iniParams.size() != G->config.iniParamsReserved) {
			LogInfo("  Resizing IniParams from %Ii to %d\n", G->config_d3d11.iniParams.size(), G->config.iniParamsReserved);
			device->CreateIniParamResources();
			context->Bind3DMigotoResources();
		}

		context->InitIniParams();
	} else {
		// We used to use GetImmediateContext here, which would ensure
		// that the D3D11Context had been created if it didn't exist
		// for some reason, but that doesn't work in the case of
		// hooking. I'm not positive we actually needed that (and if we
		// did the [Present] command list would also be broken), so
		// rather than continue to use it, issue a warning if the
		// D3D11Context doesn't exist.
		LogOverlay(LOG_DIRE, "BUG: No D3D11Context at ReloadConfig - please report this\n");
	}
	phase.reset();

	// Handle unknown persistent variables discovered by LoadConfigFile().
	// This is done after [Constants] initialization so that the current reload
	// has fully established which variables are recognised before deciding
	// whether unknown variables should be retained or removed.
	{
		CriticalSectionGuard(&G->locks.mCriticalSection);
		HandleUnknownPersistentSettings();
	}

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	const auto stop = std::chrono::high_resolution_clock::now();
	const std::chrono::duration<float> duration = stop - start;

	LogOverlayW(LOG_INFO, L"> Reloaded config in %.3fs\n", duration.count());

	LogLogWriteTiming();

	// Disk IO, so it stays out of the reported reload time.
	// Make any deferred ShaderRegex cache metadata writes durable before the reload finishes,
	// so a subsequent (non-generation-changing) reload doesn't lose records that were still sitting in the dirty buffer:
	phase.emplace("regex and bytecode cache flush");
	if (!shader_regex_cache_flush())
		LogWarning("ShaderRegexCache: reload flush FAILED\n");
	if (!shader_bytecode_record_flush())
		LogWarning("ShaderBytecodeRecord: reload flush FAILED\n");
}
