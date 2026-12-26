#pragma once

// A key the test presses and releases through a bool.

#include "Core/Input/InputActions.h"

namespace xxmi::test {

class FakeButton : public InputButton {
public:
	bool *state;

	explicit FakeButton(bool *state) : state(state) {}

	bool CheckState() override { return *state; }
};

}
