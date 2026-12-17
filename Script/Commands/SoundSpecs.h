#pragma once

#include <memory>

#include "../../Core/Expressions/Expression.h"
#include "BackendObject.h"

namespace xxmi {

// "play = SoundFoo" or "play = SoundFoo, <expression>": the sound is the backend's own object.
struct PlaySoundSpec {
	BackendObject *sound = nullptr;
	// Empty unless the line gave a start offset in milliseconds.
	std::unique_ptr<Expression> start_ms;
};

// "stop = SoundFoo"
struct StopSoundSpec {
	BackendObject *sound = nullptr;
};

}
