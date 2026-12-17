#pragma once

#include <string>

#include "BackendObject.h"
#include "ParseEnvironment.h"

namespace xxmi {

// Both times are in milliseconds, as the offset `play` takes is.
enum class SoundProperty {
	INVALID,
	POSITION,
	LENGTH,
	PLAYING,
	SPEED,
	VOLUME,
};

struct ParsedSoundOperand {
	BackendObject *sound = nullptr;
	SoundProperty property = SoundProperty::INVALID;
};

// `SoundFoo->position`: the sound the name finds, preferring one of the ini's own namespace, and the property it is asked for.
bool ParseSoundOperand(ParseEnvironment &environment, const std::wstring &token, const std::wstring *ini_namespace,
		ParsedSoundOperand *out);

}
