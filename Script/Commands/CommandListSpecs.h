#pragma once

namespace xxmi {

struct ExplicitCommandListSection;

// "CommandListFoo = CommandListBar": replaces the commands of dst with those of src, or with none when src is null.
struct CopyCommandListSpec {
	ExplicitCommandListSection *src = nullptr;
	ExplicitCommandListSection *dst = nullptr;
};

}
