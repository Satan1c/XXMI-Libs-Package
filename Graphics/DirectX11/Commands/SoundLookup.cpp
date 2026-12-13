#include "SoundLookup.h"
#include "../IniHandler.h"
#include "../Sound/SoundEngine.h"
#include "../../Common/log.h"

SoundEngine::Section *FindSound(const std::wstring *name, const std::wstring *ini_namespace)
{
	std::wstring namespaced_section;

	if (get_namespaced_section_name_lower(name, ini_namespace, &namespaced_section)) {
		SoundEngine::Section *sound = SoundEngine::Find(namespaced_section);

		if (sound)
			return sound;
	}

	return SoundEngine::Find(*name);
}

SoundEngine::Section *FindSound(const std::wstring *name, const std::wstring *ini_namespace,
		const wchar_t *section, const wchar_t *key)
{
	SoundEngine::Section *sound = FindSound(name, ini_namespace);
	if (!sound)
		LogOverlayW(LOG_WARNING, L"Unknown sound \"%ls\"\n - [%ls] %ls\n", name->c_str(), section, key);

	return sound;
}
