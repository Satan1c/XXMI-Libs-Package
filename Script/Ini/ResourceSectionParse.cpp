#include "ResourceSectionParse.h"
#include "DxgiFormatNames.h"
#include "EnumOptionParse.h"
#include "IniSettings.h"
#include "../Host/IniHost.h"
#include "../../Core/UavCounter.h"

#include <algorithm>
#include <cwctype>

namespace xxmi {

using std::wstring;

namespace {

void warn(const std::wstring &message)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn)
		policy.warn(message);
}

static void ParseUavCounterKey(const wchar_t *section_name, uint32_t &uav_counter)
{
	int value = GetIniInt(section_name, L"uav_counter", -1, nullptr);

	if (!ParseUavCounter(value, &uav_counter))
		warn(L"Invalid uav_counter: " + std::to_wstring(value) + L" (use 0 or more, or -1 to leave the count alone)\n - [" + section_name + L"]\n");
}

}

std::wstring ResourceSectionId(const wchar_t *section_name, const wchar_t *resource_id_suffix)
{
	wstring resource_id(section_name);
	if (resource_id_suffix != nullptr) {
		resource_id += L"_";
		resource_id += resource_id_suffix;
	}

	// Convert section name to lower case so our keys will be consistent in the unordered_map:
	std::transform(resource_id.begin(), resource_id.end(), resource_id.begin(), ::towlower);

	return resource_id;
}

void ParseResourceSectionDesc(const wchar_t *section_name, CustomResourceDesc &resource,
		uint32_t &uav_counter, DxgiFormatCode &runtime_format, SectionFilenameResolver resolve_filename,
		void (*warn_option)(wchar_t *), ResourceDataWarning warn_narrow)
{
	wchar_t setting[INI_SETTINGS_BUFFER];

	resource.max_copies_per_frame = GetIniInt(section_name, L"max_copies_per_frame", 0, nullptr);

	if (GetIniStringAndLog(section_name, L"filename", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.filename = resolve_filename(section_name, setting);
	}

	resource.override_type = GetIniEnumClass(section_name, L"type", CustomResourceType::INVALID, nullptr, CustomResourceTypeNames);

	if (GetIniString(section_name, L"format", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_format = ParseDxgiFormatCode(setting, true);
		if (resource.override_format == kDxgiFormatInvalid) {
			warn(L"Unknown format \"" + std::wstring(setting) + L"\"\n - [" + section_name + L"]\n");
		} else {
			LogIniSettingValue(L"format", std::string(DxgiFormatName(resource.override_format)));
		}
	}

	resource.override_color_space = GetIniEnumClass(section_name, L"color_space", CustomColorSpace::DEFAULT, nullptr, CustomColorSpaceNames);
	resource.override_width = GetIniInt(section_name, L"width", -1, nullptr);
	resource.override_height = GetIniInt(section_name, L"height", -1, nullptr);
	resource.override_depth = GetIniInt(section_name, L"depth", -1, nullptr);
	resource.override_mips = GetIniInt(section_name, L"mips", -1, nullptr);
	resource.override_array = GetIniInt(section_name, L"array", -1, nullptr);
	resource.override_msaa = GetIniInt(section_name, L"msaa", -1, nullptr);
	resource.override_msaa_quality = GetIniInt(section_name, L"msaa_quality", -1, nullptr);
	resource.override_byte_width = GetIniInt(section_name, L"byte_width", -1, nullptr);
	resource.override_stride = GetIniInt(section_name, L"stride", -1, nullptr);
	ParseUavCounterKey(section_name, uav_counter);

	resource.width_multiply = GetIniFloat(section_name, L"width_multiply", 1.0f, nullptr);
	resource.height_multiply = GetIniFloat(section_name, L"height_multiply", 1.0f, nullptr);

	if (GetIniStringAndLog(section_name, L"bind_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_bind_flags = ParseEnumOptionString<const wchar_t*, CustomResourceBindFlags, wchar_t*>
			(CustomResourceBindFlagNames, setting, nullptr, warn_option);
	}

	if (GetIniStringAndLog(section_name, L"misc_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_misc_flags = ParseEnumOptionString<const wchar_t*, ResourceMiscFlags, wchar_t*>
			(ResourceMiscFlagNames, setting, nullptr, warn_option);
	}

	ParseResourceInitialData(resource, section_name, runtime_format, warn_narrow);
}

}
