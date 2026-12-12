#pragma once

namespace xxmi {

// For cases where implementing InputListener is overkill
// (when a key binding's handler needs no instance specific information),
// a callback function may be used with this type signature.
// A callback that needs a graphics device reaches it through its backend,
// like the listeners do.
using InputCallback = void (*)(void *private_data);

}
