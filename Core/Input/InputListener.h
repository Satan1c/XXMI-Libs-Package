#pragma once

#include <cstdint>

namespace xxmi {

enum class InputDisableScope : std::int8_t {
	INVALID = -1,
	NONE    = 0,
	MODS    = 1,
	ALL     = 2,
};

// Receives the key events of an InputAction.
// A listener that needs a graphics device reaches it through its backend:
// the Core input logic carries none.
class InputListener {
public:
	virtual ~InputListener() = default;

	virtual void DownEvent() = 0;
	virtual void UpEvent() {}
};

}
