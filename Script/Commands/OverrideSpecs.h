#pragma once

#include "ResourceTargetParse.h"

namespace xxmi {

class PresetOverride;

// "checktextureoverride = ps-t0": runs the command lists of the texture override the target resolves to.
struct CheckTextureOverrideSpec {
	ParsedResourceTarget target;
	// With an explicit list the pre and post lists of the override run together.
	bool run_pre_and_post_together = false;
};

// "preset = PresetFoo" and "exclude_preset = PresetFoo".
struct PresetSpec {
	PresetOverride *preset = nullptr;
	bool exclude = false;
};

}
