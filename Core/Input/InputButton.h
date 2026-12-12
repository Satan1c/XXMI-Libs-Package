#pragma once

namespace xxmi {

// A source of key state, such as one polled keyboard key or controller button.
class InputButton {
public:
	virtual ~InputButton() = default;

	virtual bool CheckState() = 0;
};

}
