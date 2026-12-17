#pragma once

#include <string>

#include "../../../Script/Commands/BackendObject.h"

namespace SoundEngine { class Section; }

// The parse environment's view of a sound: the section stored under the exact key, and whether it overlaps.
xxmi::BackendObject *FindSoundByKey(const std::wstring &key);
bool SoundOverlaps(const xxmi::BackendObject &sound);
