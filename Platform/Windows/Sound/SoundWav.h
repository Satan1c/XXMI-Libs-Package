#pragma once

#include <string>

namespace SoundEngine {

	// Why DirectXTK refused this file, in words a mod author can act on.
	// DirectXTK reports its own reason through OutputDebugString only,
	// which a release build drops, so the file is read again here.
	std::wstring wav_problem(const std::wstring &path);
}
