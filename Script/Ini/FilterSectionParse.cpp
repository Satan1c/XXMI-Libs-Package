#include "FilterSectionParse.h"
#include "DxgiFormatNames.h"
#include "IniSettings.h"
#include "IniSectionRules.h"

#include <algorithm>
#include <cwctype>

namespace xxmi {

static void ParseFilterSection(const wchar_t *section_name,
		FilterDesc &filter, void (*warn)(const std::wstring &))
{
	wchar_t setting[INI_SETTINGS_BUFFER];

	if (GetIniString(section_name, L"match_format", 0, setting, INI_SETTINGS_BUFFER)) {
		filter.match_format = ParseDxgiFormatCode(setting, true);
		if (filter.match_format == kDxgiFormatInvalid) {
			warn(L"Unknown match_format \"" + std::wstring(setting) + L"\"\n - [" + section_name + L"]\n");
		} else {
			LogIniSettingValue(L"match_format", std::string(DxgiFormatName(filter.match_format)));
			filter.is_empty = false;
		}
	}

	bool found = false;
	filter.match_dhash = GetIniHash(section_name, L"match_dhash", 0, &found);
	if (found)
		filter.is_empty = false;

	filter.match_confidence = GetIniFloat(section_name, L"match_confidence", 0.75f, &found);
	filter.match_confidence = std::min(std::max(0.0f, filter.match_confidence), 1.0f);
	if (found)
		filter.is_empty = false;
}

void ParseFilterSections(IniSections &ini_sections, FilterLookup get_filter,
		void (*log_section)(const std::wstring &), void (*warn)(const std::wstring &))
{
	IniSections::iterator lower = ini_sections.lower_bound(std::wstring(L"Filter"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, std::wstring(L"Filter"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		std::wstring section_name = i->first;

		log_section(L"[" + section_name + L"]\n");

		std::wstring filter_id(section_name);
		std::transform(filter_id.begin(), filter_id.end(), filter_id.begin(), ::towlower);

		FilterDesc &filter = get_filter(filter_id);
		filter.name = filter_id;
		ParseFilterSection(section_name.c_str(), filter, warn);
	}
}

}
