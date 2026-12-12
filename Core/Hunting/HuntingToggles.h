#pragma once

namespace xxmi::hunting {

// Input callbacks (xxmi::InputCallback); none of them use their private_data.
void ToggleHunting(void *private_data);
void DisableFix(void *private_data);
void EnableFix(void *private_data);
void DisableDeferred(void *private_data);
void EnableDeferred(void *private_data);

}
