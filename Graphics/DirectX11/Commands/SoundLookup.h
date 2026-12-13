#pragma once

#include <string>

namespace SoundEngine { class Section; }

// The [Sound*] an ini line named,
// preferring one the ini that named it declared itself,
// over one of the same name in the global namespace.
SoundEngine::Section *FindSound(const std::wstring *name, const std::wstring *ini_namespace);

// As above, but null with a warning naming the line if there is none.
// The operand parser uses the lookup alone: it tries other readings of a token,
// and reports the token itself if none of them fit.
SoundEngine::Section *FindSound(const std::wstring *name, const std::wstring *ini_namespace,
		const wchar_t *section, const wchar_t *key);
