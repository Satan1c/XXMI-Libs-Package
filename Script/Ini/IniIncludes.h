#pragma once

#include "IniDocument.h"

#include <functional>
#include <set>

namespace xxmi {

// Processes [Include] sections in order, including sections introduced by each newly loaded file.
void ParseIncludedIniFiles(IniSections &sections,
		const std::function<void(const std::wstring &)> &include_file,
		const std::function<void(const std::wstring &)> &include_recursive,
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));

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
