#pragma once

#include "../State/HuntingState.h"

namespace xxmi::hunting {

// Key bindings only act while hunting is fully enabled, not soft disabled.
inline bool HuntingEnabled(const HuntingState &hunting)
{
	return hunting.hunting == HUNTING_MODE_ENABLED;
}

}
