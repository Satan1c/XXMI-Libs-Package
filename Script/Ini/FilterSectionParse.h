#pragma once

#include "IniDocument.h"
#include "CustomResourceDesc.h"

namespace xxmi {

struct FilterDesc {
	std::wstring name;
	bool is_empty = true;

	std::uint64_t match_dhash = 0;
	DxgiFormatCode match_format = 0; // DXGI_FORMAT_UNKNOWN
	float match_confidence = 0.75f;
};

using FilterLookup = FilterDesc &(*)(const std::wstring &id);

// The backend owns live filter objects and provides their descriptions in-place.
void ParseFilterSections(IniSections &ini_sections, FilterLookup get_filter,
		void (*log_section)(const std::wstring &), void (*warn)(const std::wstring &));

}
