#pragma once

#include "CustomResourceDesc.h"
#include "ResourceDataParse.h"

namespace xxmi {

using SectionFilenameResolver = std::wstring (*)(const wchar_t *section_name, const wchar_t *filename);

std::wstring ResourceSectionId(const wchar_t *section_name, const wchar_t *suffix = nullptr);

// The backend inserts its live resource before calling this parser, and supplies filename resolution.
void ParseResourceSectionDesc(const wchar_t *section_name, CustomResourceDesc &resource,
		uint32_t &uav_counter, DxgiFormatCode &runtime_format, SectionFilenameResolver resolve_filename,
		void (*warn_option)(wchar_t *), ResourceDataWarning warn_narrow);

}
