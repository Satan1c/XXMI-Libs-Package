#pragma once

namespace xxmi::core {

// What `SoundFoo->Status` reads as, so the numbers are part of the ini language.
enum class SoundStatus {
	STOPPED = 0,
	LOADING = 1, // Never for a sound that was loaded with the config
	PLAYING = 2,
	FINISHED = 3,
	FAILED = 4,
};

}
