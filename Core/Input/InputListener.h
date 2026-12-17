#pragma once

#include <cstdint>

#include "../../Graphics/Common/EnumName.h"

namespace xxmi {

enum class InputDisableScope : std::int8_t {
	INVALID = -1,
	NONE    = 0,
	MODS    = 1,
	ALL     = 2,
};

static constexpr EnumName_t<const wchar_t*, InputDisableScope> InputDisableScopeNames[] = {
	{L"mods", InputDisableScope::MODS},
	{L"all", InputDisableScope::ALL},

	{nullptr, InputDisableScope::INVALID} // End of list marker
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
