#pragma once

#include "CustomResourceDesc.h"

namespace xxmi {

// Fills the existing malloc/realloc buffer fields. Quoted text may imply an
// out-of-band byte format without changing the section's explicit override.
using ResourceDataWarning = void (*)(const std::string &message);

void ParseResourceInitialData(CustomResourceDesc &resource, const wchar_t *section, DxgiFormatCode &runtime_format,
		ResourceDataWarning warn_narrow);

}
