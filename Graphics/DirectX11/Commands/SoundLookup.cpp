#include "SoundLookup.h"
#include "../IniHandler.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"

xxmi::BackendObject *FindSoundByKey(const std::wstring &key)
{
	return SoundEngine::Find(key);
}

bool SoundOverlaps(const xxmi::BackendObject &sound)
{
	return static_cast<const SoundEngine::Section &>(sound).Overlaps();
}
