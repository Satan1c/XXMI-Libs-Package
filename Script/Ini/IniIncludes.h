#pragma once

#include <string>
#include <functional>
#include <string_view>
#include "Script/Ini/IniDocument.h"
#include "Script/Commands/CommandRegistry.h"
#include <set>

namespace xxmi {

class ParseEnvironment;

bool CheckIncludeCondition(ParseEnvironment &environment, const std::wstring &value, const std::wstring &ini_namespace,
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));
bool ParseIniFloat(ParseEnvironment &environment, const std::wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const std::wstring &value, float &out, bool warn,
		void (*warning)(const std::wstring &));
bool EvaluateIniExpression(ParseEnvironment &environment, const std::wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring &raw,
		const wchar_t *type_name, bool warn, bool &warned, bool &parsed, float &out,
		void (*warning)(const std::wstring &));

}

namespace xxmi {

using IniProgramParser = std::function<bool(const IniCommandLine &)>;
using IniProgramWarning = void (*)(const std::wstring &);

// Compiles ordered INI lines into phase-specific programs with a shared local scope.
void CompileIniProgram(const wchar_t *section, IniSectionVector &lines, ScriptProgram &pre,
		ScriptProgram *post, const wchar_t *const *whitelist, std::wstring_view user_namespace,
		const IniProgramParser &parse, IniProgramWarning warn);

}

namespace xxmi {

// Processes [Include] sections in order, including sections introduced by each newly loaded file.
// include_recursive passes every file it finds to load_file, which skips the ones already loaded.
void ParseIncludedIniFiles(IniSections &sections,
		const std::function<void(const std::wstring &)> &include_file,
		const std::function<void(const std::wstring &, const std::function<void(const std::wstring &)> &load_file)> &include_recursive,
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));

// Whether the INI file lies in the folder or below it, compared as Windows does: without case and with either slash.
bool IsIniInFolder(std::wstring_view ini_path, std::wstring_view folder);

// Warns about each of the keys that a file other than d3dx.ini sets in the section.
void WarnOfIncludedKeys(const IniSections &sections, std::wstring_view section,
		const std::vector<std::wstring_view> &keys, void (*warn)(const std::wstring &));

// Directory entries are ordered case-insensitively, with INIs processed before subdirectories.
struct IniDirectoryEntries {
	std::set<std::wstring, WStringInsensitiveLess> ini_files;
	std::set<std::wstring, WStringInsensitiveLess> directories;

	bool AddEntry(const std::wstring &name, bool directory);
};

void WalkIncludedIniFiles(const std::wstring &rel_path,
		const std::function<bool(const std::wstring &, IniDirectoryEntries &)> &read_directory,
		const std::function<void(const std::wstring &)> &parse_file);

}
